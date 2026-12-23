#include "engine/live/Playback.h"

#include <limits>

namespace bitlody::engine {

namespace {

constexpr int kMostInputs = 64;
constexpr double kLoadSeconds = 0.3;        // over which the CPU load is averaged
constexpr double kLongestGuess = 0.05;      // seconds for which the position runs on when the audio is late

double clockSeconds() noexcept { return juce::Time::getMillisecondCounterHiRes() * 0.001; }

SongPlace placeAt(const TempoMap& map, double tick) noexcept { return {tick, map.ticksToSeconds(tick), map.bpmAt(tick)}; }

}  // namespace

// -------------------------------------------------------------------------------- message thread
void Playback::restart(const Pause&, const Format& format, std::unique_ptr<const Plan> plan) {
    format_ = format;
    block_.sampleRate = format.sampleRate;
    blockSeconds_.store(format.blockFrames / format.sampleRate, std::memory_order_relaxed);
    live.restart(format.sampleRate, format.blockFrames);
    metronome_.prepare(format.sampleRate);
    follow(std::move(plan));
    catchUp();
    plans_.collect();
    if (std::exchange(counting_, {}).left > 0) transport_.play();       // it was counted in frames of the old rate
}

void Playback::follow(std::unique_ptr<const Plan> plan) {
    graphLatency_.store(plan->latency, std::memory_order_relaxed);
    plans_.publish(std::move(plan));
}

void Playback::setWorkers(const Pause&, const Workers::Settings& settings) { workers_.start(settings); }

void Playback::order(const TransportOrder& order) noexcept {
    order_ = order;
    ordered_.write(order);
    orders_.post(order);
}

void Playback::orderNow(const TransportOrder& o) noexcept {
    const Pause pause(*this);
    order(o);
    catchUp();
}

void Playback::setMetronome(bool on, float gain) noexcept {
    metronomeOn_.store(on, std::memory_order_relaxed);
    metronomeGain_.store(gain, std::memory_order_relaxed);
}

// ------------------------------------------------------------------------------------- any thread
Playback::State Playback::state() const noexcept {
    const TransportOrder order = ordered_.read();
    const HeardSong heard = heard_.read();
    State s;
    s.recording = order.recording;
    if (order.playing) s.countIn = heard.start == order.start ? heard.countIn : order.countIn;
    s.playing = order.playing && s.countIn == 0;
    s.at = order.at;
    if (heard.jump != order.jump) return s;             // not carried out yet
    s.at = heard.at;
    if (heard.time <= 0.0 || !heard.playing || !order.playing) return s;

    const double seconds = std::clamp(clockSeconds() - heard.time, 0.0, 2.0 * blockSeconds_.load(std::memory_order_relaxed) + kLongestGuess) - heard.wait;
    if (seconds <= 0.0) return s;
    s.at.seconds += seconds;
    s.at.tick += seconds * heard.at.bpm / 60.0 * static_cast<double>(kTicksPerBeat);
    const double loop = heard.loopEnd.tick - heard.loopStart.tick;
    if (loop > 0.0 && heard.at.tick < heard.loopEnd.tick && s.at.tick >= heard.loopEnd.tick) {
        const double ticks = std::fmod(s.at.tick - heard.loopEnd.tick, loop);
        s.at = heard.loopStart;
        s.at.tick += ticks;
        s.at.seconds += ticks / static_cast<double>(kTicksPerBeat) * 60.0 / heard.loopStart.bpm;
    }
    return s;
}

// ----------------------------------------------------------------------------------- audio thread
void Playback::catchUp() noexcept {
    if (const Plan* next = plans_.take()) {
        graph_.adopt(*next, plan_.get(), transport_);
        plans_.retire(plan_.release());
        plan_.reset(next);
    }
    TransportOrder order;
    if (plan_ != nullptr && orders_.take(order)) carryOut(order);
}

void Playback::carryOut(const TransportOrder& o) noexcept {
    if (o.panic != done_.panic) {
        graph_.silence(*plan_);
        metronome_.silence();
    }
    const bool restart = o.start != done_.start;
    if (!o.playing || restart) {
        transport_.stop();
        counting_ = {};
        metronome_.cancel();
    }
    if (o.jump != done_.jump) transport_.locate(o.at.tick);
    if (o.playing && restart) {
        if (o.countIn > 0) startCounting(o);
        else transport_.play();
    }
    done_ = o;
}

// The clicks fall on the beats that the song would have had before its start.
void Playback::startCounting(const TransportOrder& o) noexcept {
    const TempoMap& map = plan_->time->map;
    const auto at = static_cast<Tick>(std::floor(o.at.tick));
    const Meter meter = map.meterAt(at);
    const Tick beat = kTicksPerBeat * 4 / meter.den, inBar = at - map.barStart(map.barIndexAt(at)), late = inBar % beat;
    counting_.beat = 60.0 / map.bpmAt(o.at.tick) * 4.0 / meter.den * format_.sampleRate;
    counting_.shift = late == 0 ? 0.0 : 1.0 - static_cast<double>(late) / static_cast<double>(beat);
    counting_.beats = o.countIn;
    counting_.perBar = meter.num;
    counting_.firstInBar = static_cast<int>(inBar / beat) + (late == 0 ? 0 : 1);
    counting_.next = 0;
    counting_.total = counting_.left = std::llround(o.countIn * counting_.beat);
}

void Playback::process(const float* const* inputs, int inputCount, float* left, float* right, int frames, double now) noexcept {
    const juce::ScopedNoDenormals noDenormals;
    clearAudio(left, frames);
    clearAudio(right, frames);
    const juce::SpinLock::ScopedTryLockType gate(gate_);
    if (!gate.isLocked() || frames <= 0) return;
    const auto began = juce::Time::getHighResolutionTicks();
    catchUp();
    if (plan_ == nullptr) return;

    const bool clocked = now > 0.0;
    const int liveCount = live.take(now, frames, events_);
    if (!keysToFocus_.load(std::memory_order_relaxed))
        for (int i = 0; i < liveCount; ++i)
            if (LiveEvent& e = events_[static_cast<std::size_t>(i)]; e.device < 0) e.toFocus = false;

    if (clocked) publish(live.began());
    for (int done = 0; done < frames;) done += run(inputs, inputCount, liveCount, left, right, frames, done, clocked);
    if (!clocked) publish(0.0);

    scope.writeMono(left, right, frames);
    metronome_.process(metronomeGain_.load(std::memory_order_relaxed), left, right, frames);
    preview.process(format_.sampleRate, left, right, frames);

    const double available = frames / format_.sampleRate, used = juce::Time::highResolutionTicksToSeconds(juce::Time::getHighResolutionTicks() - began);
    const float before = load_.load(std::memory_order_relaxed);
    load_.store(before + (static_cast<float>(used / available) - before) * static_cast<float>(1.0 - std::exp(-available / kLoadSeconds)), std::memory_order_relaxed);
    if (clocked && used > available) overruns_.fetch_add(1, std::memory_order_relaxed);
}

// One piece of the callback. Returns its length.
int Playback::run(const float* const* inputs, int inputCount, int liveCount, float* left, float* right, int frames, int done, bool clocked) noexcept {
    int n = std::min(frames - done, format_.longestRun());
    const int untilStart = static_cast<int>(std::min<std::int64_t>(counting_.left, std::numeric_limits<int>::max()));
    if (untilStart > 0) {
        n = std::min(n, untilStart);
        const std::int64_t elapsed = counting_.total - counting_.left;
        for (; counting_.next < counting_.beats && counting_.at(counting_.next) < elapsed + n; ++counting_.next)
            metronome_.strike(static_cast<int>(counting_.at(counting_.next) - elapsed) + done + plan_->latency, (counting_.firstInBar + counting_.next) % counting_.perBar == 0);
    }
    n = transport_.advance(n, block_);

    std::array<const float*, kMostInputs> here{};
    Graph::Io io;
    io.live = events_.data();
    io.liveCount = liveCount;
    io.liveOffset = done;
    io.focus = focus_.load(std::memory_order_relaxed);
    io.inputs = here.data();
    io.inputCount = std::min(inputCount, kMostInputs);
    for (int c = 0; c < io.inputCount; ++c) here[static_cast<std::size_t>(c)] = inputs[c] != nullptr ? inputs[c] + done : nullptr;
    io.recording = done_.recording;
    graph_.run(*plan_, block_, io, workers_, threads_.load(std::memory_order_relaxed));
    copyAudio(graph_.left(), left + done, n);
    copyAudio(graph_.right(), right + done, n);

    if (metronomeOn_.load(std::memory_order_relaxed)) metronome_.follow(block_, plan_->latency + done);
    if (done_.take != nullptr) {
        const int heardLater = plan_->latency + format_.outputLatency;
        done_.take->capture(*plan_, block_, io, {heardLater + (clocked ? format_.blockFrames : 0), heardLater + format_.inputLatency}, untilStart);
    }
    if (untilStart > 0 && (counting_.left -= n) == 0) transport_.play();
    return n;
}

void Playback::publish(double time) noexcept {
    const TempoMap& map = plan_->time->map;
    const int latency = plan_->latency + format_.outputLatency;
    HeardSong h;
    h.start = done_.start;
    h.jump = done_.jump;
    h.time = time;
    h.at = placeAt(map, transport_.tickArriving(latency));
    if (plan_->loop.enabled) {
        h.loopStart = placeAt(map, plan_->loopStart * static_cast<double>(kTicksPerBeat));
        h.loopEnd = placeAt(map, plan_->loopEnd * static_cast<double>(kTicksPerBeat));
    }
    h.wait = transport_.untilArrival(latency) / format_.sampleRate;
    h.countIn = counting_.left > 0 ? static_cast<int>(std::ceil(static_cast<double>(counting_.left) / counting_.beat)) : 0;
    h.playing = transport_.playing();
    heard_.write(h);
}

}  // namespace bitlody::engine
