// "sampler": plays one recording over the keyboard, or its slices from C2 upwards.
//
// The JSON state (recording, start, end, loop, slices) is turned into a Program on a normal thread and handed
// to the audio thread. A note reads the recording through SampleData; whenever it has to jump somewhere else
// - because the user moved a loop point, say - it crosses over from the old place within a few milliseconds.
//
// DeviceVisuals::values: play positions of the first 16 voices as a fraction of the file, -1 = voice is idle.
#include "devices/analog/Common.h"
#include "devices/analog/Instruments.h"
#include "devices/analog/SampleData.h"
#include "devices/analog/VoiceFilter.h"
#include "dsp/Envelope.h"
#include "dsp/Voices.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::analog {

namespace {

enum class P : int {
    tune, fine, keyTrack, oneShot, loopFade,
    filterType, filterSlope, cutoff, resonance, drive, filterKey, filterEnv, filterVelocity,
    filterAttack, filterDecay, filterSustain, filterRelease,
    attack, decay, sustain, release,
    mode, voices, glide, bendRange, wheelVibrato, velocity, width, gain,
    count
};

constexpr int kMaxVoices = 32, kFirstSliceKey = 36, kMaxSlices = 128 - kFirstSliceKey;
constexpr float kVelocityDepth = 48.0f;     // semitones of cutoff between the softest and the loudest note

enum class LoopMode { off, forward, pingpong };

// What a key plays. Positions count in frames of `data`.
struct Region {
    const SampleData* data = nullptr;
    double start = 0.0, end = 0.0;
    LoopMode loop = LoopMode::off;
    double loopStart = 0.0, loopEnd = 0.0;
    double cycleStart = 0.0, cycle = 0.0;   // cycle > 0: `data` was written by unroll(), one pass of the loop is this long

    double loopLength() const noexcept { return loopEnd - loopStart; }
    // The same place in the recording itself.
    double original(double position) const noexcept { return cycle > 0.0 && position > cycleStart ? cycleStart + std::fmod(position - cycleStart, cycle) : position; }
};

struct Program {
    std::uint32_t serial = 0;
    std::shared_ptr<const SampleData> sample;                   // null: silence
    std::shared_ptr<const SampleData> cycles;                   // for very short loops, see unroll()
    std::vector<std::shared_ptr<const SampleData>> keepAlive;   // what notes may still be playing when this program takes over
    double root = 60.0;
    Region once, looped;                                        // the recording for one-shot notes and for held ones
    std::vector<Region> slices;                                 // when not empty, they are played instead

    // Null when the key is silent.
    const Region* regionFor(int pitch, bool oneShot) const noexcept {
        if (!sample) return nullptr;
        if (slices.empty()) return oneShot ? &once : &looped;
        const int i = pitch - kFirstSliceKey;
        return i >= 0 && i < static_cast<int>(slices.size()) ? &slices[static_cast<std::size_t>(i)] : nullptr;
    }
};

// ----------------------------------------------------------------------------------- loading (normal threads)

// Interpolation looks at the frames around a position, across the seam of a loop too. Loops that are not
// much longer than that - single cycles of a waveform - are therefore written out several times.
constexpr double kShortLoop = 4096.0;

std::shared_ptr<const SampleData> unroll(const SampleData& sample, Region& region) {
    const auto loopStart = static_cast<std::int64_t>(std::llround(region.loopStart)), length = std::max<std::int64_t>(2, std::llround(region.loopLength()));
    const std::int64_t passes = static_cast<std::int64_t>(std::ceil(kShortLoop / static_cast<double>(length)));
    const auto view = sample.viewFor(1.0);
    AudioData out = AudioData::silence(sample.stereo() ? 2 : 1, loopStart + 3 * passes * length, sample.sampleRate());
    for (std::int64_t i = 0; i < out.frames(); ++i) {
        const std::int64_t from = i < loopStart ? i : loopStart + (i - loopStart) % length;
        const StereoSum s = sample.read(view, static_cast<double>(from));
        out.channels[0][static_cast<std::size_t>(i)] = s.left;
        if (out.numChannels() > 1) out.channels[1][static_cast<std::size_t>(i)] = s.right;
    }
    region.cycleStart = static_cast<double>(loopStart);
    region.cycle = static_cast<double>(length);
    region.loopStart = static_cast<double>(loopStart + passes * length);        // equal passes in front and behind
    region.loopEnd = static_cast<double>(loopStart + 2 * passes * length);
    return SampleData::derive(std::move(out), sample);
}

// A soft plucked C4, so that a new sampler makes music before it has a recording.
AudioDataPtr builtInTone() {
    static const AudioDataPtr tone = [] {
        constexpr double rate = 48000.0, seconds = 3.2;
        auto audio = std::make_shared<AudioData>(AudioData::silence(2, static_cast<std::int64_t>(rate * seconds), rate));
        constexpr std::array<double, 9> level = {1.0, 0.5, 0.24, 0.15, 0.07, 0.05, 0.028, 0.018, 0.01};
        for (std::size_t c = 0; c < 2; ++c)
            for (std::size_t h = 0; h < level.size(); ++h) {
                const double n = static_cast<double>(h) + 1.0;
                const double hz = 440.0 * std::exp2(-9.0 / 12.0) * n * std::exp2((c == 0 ? 0.7 : -0.7) / 1200.0);
                const double fall = 1.9 * (1.0 + 0.7 * (n - 1.0)), step = 2.0 * std::numbers::pi * hz / rate;
                for (std::size_t i = 0; i < audio->channels[c].size(); ++i) {
                    const double t = static_cast<double>(i) / rate, rise = std::min(1.0, t / 0.004), fade = std::min(1.0, (seconds - t) / 0.3);
                    audio->channels[c][i] += static_cast<float>(0.2 * level[h] * rise * rise * (3.0 - 2.0 * rise) * fade * std::exp(-fall * t) * std::sin(step * static_cast<double>(i)));
                }
            }
        return std::shared_ptr<const AudioData>(std::move(audio));
    }();
    return tone;
}

double number(const Json& state, const char* key, double fallback, double low, double high) {
    const auto it = state.find(key);
    if (it == state.end() || !it->is_number()) return fallback;
    const double v = it->get<double>();
    return std::isfinite(v) ? std::clamp(v, low, high) : fallback;
}
std::string text(const Json& state, const char* key) {
    const auto it = state.find(key);
    return it != state.end() && it->is_string() ? it->get<std::string>() : std::string();
}
// Where the slices begin, in order.
std::vector<double> sliceStarts(const Json& state) {
    std::vector<double> starts;
    const auto it = state.is_object() ? state.find("slices") : state.end();
    if (it == state.end() || !it->is_array()) return starts;
    for (const auto& c : *it)
        if (c.is_number() && c.get<double>() >= 0.0 && c.get<double>() < 1.0) starts.push_back(c.get<double>());
    std::sort(starts.begin(), starts.end());
    starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
    if (starts.size() > static_cast<std::size_t>(kMaxSlices)) starts.resize(static_cast<std::size_t>(kMaxSlices));
    return starts;
}

// -------------------------------------------------------------------------------------------- one note
struct Shared {
    explicit Shared(const std::vector<ParamSpec>& specs) : params(specs) {}

    ParamBank<P> params;
    Controllers controllers;
    const Program* program = nullptr;
    FilterType filterType = FilterType::low;
    bool filterOn = false, steep = true;
    float sampleRate = 48000.0f, msPerTick = 0.333f;
    float lastPitch = -1.0f;                            // where a glide begins; -1 = nothing played yet
    int framesToTick = kTick;
    std::uint32_t envelopeVersion = 1;
};

class SampleNote {
public:
    void attach(Shared& shared) noexcept { s_ = &shared; }
    void prepare() noexcept {
        amp_.prepare(s_->sampleRate);
        filterEnv_.prepare(s_->sampleRate / static_cast<float>(kTick));
        envelopeVersion_ = 0;
        stop();
    }
    void restructure() noexcept { filter_.configure(s_->filterType, s_->steep); }

    // ---- For Layered
    void begin(int pitch, float velocity) noexcept {
        oneShot_ = s_->params.on(P::oneShot);
        const Region* region = s_->program ? s_->program->regionFor(pitch, oneShot_) : nullptr;
        if (!region) return;
        region_ = *region;
        settleIn(*s_->program);
        key_ = pitch;
        position_ = region_.start;
        backwards_ = looped_ = false;
        ghostLeft_ = 0;
        const StereoSum first = region_.data->read(region_.data->viewFor(1.0), position_);
        fadeIn_ = std::abs(first.left) + std::abs(first.right) > 0.004f ? 0.0f : 1.0f;    // only recordings that start in mid-air need one
        const bool glides = s_->lastPitch >= 0.0f && static_cast<PlayMode>(s_->params.whole(P::mode)) != PlayMode::legato;
        glideTo(pitch, glides ? s_->lastPitch : static_cast<float>(pitch));
        velocity_ = velocity;
        fadeOut_.reset();
        amp_.kill();
        filterEnv_.kill();
        updateEnvelopes();
        amp_.noteOn();
        filterEnv_.noteOn();
        filter_.reset();
        fresh_ = true;
        update(s_->framesToTick);
    }
    void slideTo(int pitch) noexcept {
        if (!sliced_) glideTo(pitch, pitch_);
    }
    void release() noexcept { if (!oneShot_) letGo(); }
    void letGo() noexcept {
        amp_.noteOff();
        filterEnv_.noteOff();
    }
    void fadeOut() noexcept { fadeOut_.start(); }
    void stop() noexcept {
        amp_.kill();
        filterEnv_.kill();
        fadeOut_.reset();
        ghostLeft_ = 0;
    }
    bool active() const noexcept { return amp_.active(); }
    float loudness() const noexcept { return amp_.level() * (0.2f + velocity_) * fadeOut_.level(); }

    // ---- For the sampler
    // The program changed. The same recording goes on with the new settings, another one makes room.
    void follow(const Program& program) noexcept {
        if (!active()) return;
        const Region* next = program.regionFor(key_, oneShot_);
        const SampleData* old = region_.data;
        if (!next || !next->data->sameRecording(*old)) {
            fadeOut();
            return;
        }
        double to = region_.original(position_);
        region_ = *next;
        settleIn(program);
        if (region_.loop != LoopMode::off) {
            const double loopStart = region_.cycle > 0.0 ? region_.cycleStart : region_.loopStart, length = region_.cycle > 0.0 ? region_.cycle : region_.loopLength();
            if (to >= loopStart + length) to = loopStart + std::fmod(to - loopStart, length);
        } else {
            backwards_ = false;
            if (to >= region_.end) fadeOut();
        }
        if (to != position_ || old != region_.data) jump(old, to);
    }
    // Still reads something that belongs to an earlier program?
    bool lagsBehind(const Program& program) const noexcept {
        const auto current = [&](const SampleData* d) { return d == program.sample.get() || d == program.cycles.get(); };
        return active() && (!current(region_.data) || (ghostLeft_ > 0 && !current(ghost_)));
    }

    void tick() noexcept {
        if (glideTicks_ > 0) pitch_ += (target_ - pitch_) / static_cast<float>(glideTicks_--);
        else pitch_ = target_;
        updateEnvelopes();
        filterEnv_.next();
        update(kTick);
    }

    // Adds n frames.
    void render(float* outLeft, float* outRight, int n) noexcept {
        std::array<float, kTick> left, right;
        const int count = readRecording(left.data(), right.data(), n);
        for (int i = count; i < n; ++i) left[static_cast<std::size_t>(i)] = right[static_cast<std::size_t>(i)] = 0.0f;
        const bool stereo = region_.data->stereo();
        if (s_->filterOn) filter_.process(left.data(), stereo ? right.data() : nullptr, n);
        const float* second = stereo ? right.data() : left.data();
        for (int i = 0; i < n; ++i) {
            float g = amp_.next() * level_.next();
            if (fadeOut_.running()) {
                g *= fadeOut_.next();
                if (!fadeOut_.running()) amp_.kill();
            }
            outLeft[i] += g * left[static_cast<std::size_t>(i)];
            outRight[i] += g * second[i];
        }
        if (count < n) fadeOut();               // the recording is over; the filter may still ring
    }

    // Fraction of the file, as it lies on disk.
    double place() const noexcept {
        const double f = std::clamp(region_.original(position_) / static_cast<double>(region_.data->recording()->frames()), 0.0, 1.0);
        return region_.data->reversed() ? 1.0 - f : f;
    }

private:
    // What a note has to remember, because it may have to fade under a program that has nothing to do with it.
    void settleIn(const Program& program) noexcept {
        root_ = program.root;
        sliced_ = !program.slices.empty();
    }

    static constexpr int kGhost = 192;          // frames it takes to move to another place
    static constexpr float kEdge = 96.0f;       // frames of the fade at the end of a region

    void glideTo(int pitch, float from) noexcept {
        target_ = static_cast<float>(pitch);
        pitch_ = from;
        glideTicks_ = s_->params[P::glide] > 0.0f ? std::max(1, static_cast<int>(s_->params[P::glide] / s_->msPerTick)) : 0;
        if (glideTicks_ == 0) pitch_ = target_;
        s_->lastPitch = target_;
    }
    void updateEnvelopes() noexcept {
        if (envelopeVersion_ == s_->envelopeVersion) return;
        envelopeVersion_ = s_->envelopeVersion;
        const auto& p = s_->params;
        amp_.set(p[P::attack], p[P::decay], p.percent(P::sustain), p[P::release]);
        filterEnv_.set(p[P::filterAttack], p[P::filterDecay], p.percent(P::filterSustain), p[P::filterRelease]);
    }

    // Works out where everything should be `frames` from now.
    void update(int frames) noexcept {
        const auto& p = s_->params;
        const float bend = s_->controllers.bend() * p[P::bendRange] + s_->controllers.vibrato() * p[P::wheelVibrato] * 0.01f;
        const double interval = (sliced_ ? 0.0 : (pitch_ - root_) * p.percent(P::keyTrack)) + p[P::tune] + p[P::fine] * 0.01f + bend;
        const double speed = std::min(200.0, region_.data->sampleRate() / s_->sampleRate * std::exp2(interval / 12.0));
        if (fresh_) speed_ = speed;
        speedStep_ = (speed - speed_) / frames;
        view_ = region_.data->viewFor(std::max(speed, speed_));

        if (s_->filterOn) {
            const float distance = sliced_ ? 0.0f : pitch_ - 60.0f;         // the key of a slice says nothing about its pitch
            const float semitones = p.percent(P::filterKey) * distance + p[P::filterEnv] * filterEnv_.level() - p.percent(P::filterVelocity) * kVelocityDepth * (1.0f - velocity_);
            filter_.glideTo(std::clamp(p[P::cutoff] * std::exp2(semitones / 12.0f), 16.0f, 20000.0f), p.percent(P::resonance), p.percent(P::drive), s_->sampleRate, frames);
        }
        const float level = velocityGain(velocity_, p.percent(P::velocity));
        if (fresh_) level_.snap(level);
        else level_.to(level, frames);
        fresh_ = false;

        // Frames in front of the seam of a loop that are blended with those in front of its start, or after
        // the seam with those behind its end, depending on where the recording has something to offer.
        fadeBefore_ = fadeAfter_ = 0.0;
        if (region_.loop == LoopMode::forward && region_.cycle == 0.0) {
            const double wanted = std::min(static_cast<double>(p[P::loopFade]) * 0.001 * region_.data->sampleRate(), region_.loopLength());
            const double before = std::min(wanted, region_.loopStart), after = std::min(wanted, region_.data->frames() - region_.loopEnd);
            if (before >= after) fadeBefore_ = before;
            else fadeAfter_ = after;
        }
    }

    // Goes on at another place, or in other data, while the old one fades.
    void jump(const SampleData* old, double to) noexcept {
        ghost_ = old;
        ghostPosition_ = position_;
        ghostView_ = view_;
        ghostLeft_ = kGhost;
        position_ = to;
        looped_ = false;
        view_ = region_.data->viewFor(speed_);
    }

    // Rises a little faster than a straight line: a compromise between material that fits together (which
    // gets 1.5 dB louder halfway) and material that does not (1.5 dB softer).
    static float fade(double t) noexcept { return static_cast<float>(t * (1.378 - 0.378 * t)); }

    // Returns how many frames there were before the region ended.
    int readRecording(float* left, float* right, int n) noexcept {
        const SampleData& data = *region_.data;
        const bool looping = region_.loop != LoopMode::off;
        const double length = region_.loopLength();
        const double around = region_.loop == LoopMode::forward ? length : 0.0;
        for (int i = 0; i < n; ++i) {
            if (!looping && position_ >= region_.end) return i;
            StereoSum s = data.read(view_, position_, looped_ || position_ > 0.5 * data.frames() ? around : 0.0);
            if (fadeBefore_ > 0.0 && position_ > region_.loopEnd - fadeBefore_) {
                const double t = std::min(1.0, (position_ - region_.loopEnd + fadeBefore_) / fadeBefore_);
                blend(s, fade(1.0 - t), data.read(view_, position_ - length), fade(t));
            } else if (looped_ && fadeAfter_ > 0.0 && position_ < region_.loopStart + fadeAfter_) {
                const double t = std::max(0.0, (position_ - region_.loopStart) / fadeAfter_);
                blend(s, fade(t), data.read(view_, position_ + length), fade(1.0 - t));
            }
            if (ghostLeft_ > 0) {
                const float old = static_cast<float>(ghostLeft_--) * (1.0f / static_cast<float>(kGhost));
                blend(s, 1.0f - old, ghost_->read(ghostView_, ghostPosition_), old);
                ghostPosition_ += speed_;
            }
            float edge = 1.0f;
            if (!looping) edge = static_cast<float>(std::min(1.0, (region_.end - position_) / (speed_ * kEdge)));
            if (fadeIn_ < 1.0f) edge *= fadeIn_ += 1.0f / 48.0f;
            left[i] = edge * s.left;
            right[i] = edge * s.right;
            advance(length);
        }
        return n;
    }
    static void blend(StereoSum& a, float gainA, StereoSum b, float gainB) noexcept {
        a.left = gainA * a.left + gainB * b.left;
        a.right = gainA * a.right + gainB * b.right;
    }
    void advance(double length) noexcept {
        speed_ += speedStep_;
        position_ += backwards_ ? -speed_ : speed_;
        if (region_.loop == LoopMode::forward) {
            if (position_ < region_.loopEnd) return;
            position_ = region_.loopStart + std::fmod(position_ - region_.loopStart, length);
            looped_ = true;
        } else if (region_.loop == LoopMode::pingpong) {
            if (!backwards_ && position_ >= region_.loopEnd) {
                position_ = std::max(region_.loopStart, 2.0 * region_.loopEnd - position_);
                backwards_ = true;
            } else if (backwards_ && position_ <= region_.loopStart) {
                position_ = std::min(region_.loopEnd, 2.0 * region_.loopStart - position_);
                backwards_ = false;
            }
        }
    }

    Shared* s_ = nullptr;
    Region region_;
    int key_ = 0;
    double root_ = 60.0;
    bool sliced_ = false, oneShot_ = false, backwards_ = false, looped_ = false, fresh_ = true;
    double position_ = 0.0, speed_ = 1.0, speedStep_ = 0.0, fadeBefore_ = 0.0, fadeAfter_ = 0.0;
    SampleData::View view_;
    float fadeIn_ = 1.0f;

    const SampleData* ghost_ = nullptr;         // the place the note has just left
    double ghostPosition_ = 0.0;
    SampleData::View ghostView_;
    int ghostLeft_ = 0;

    float pitch_ = 60.0f, target_ = 60.0f, velocity_ = 1.0f;
    int glideTicks_ = 0;
    dsp::Adsr amp_, filterEnv_;
    std::uint32_t envelopeVersion_ = 0;
    FadeOut fadeOut_;
    Ramp level_;
    VoiceFilter filter_;
};

// --------------------------------------------------------------------------------------------- sampler
const std::vector<ParamSpec>& paramSpecs();

class Sampler final : public DeviceProcessor {
    using Pool = dsp::VoicePool<Layered<SampleNote>, kMaxVoices>;

public:
    Sampler() : shared_(paramSpecs()) {
        for (auto& v : pool_.voices)
            for (auto& note : v.cores) note.attach(shared_);
        setState(Json::object(), DeviceHost());
        prepare(48000.0, 512);
    }

    void prepare(double sampleRate, int) override {
        shared_.sampleRate = static_cast<float>(sampleRate);
        shared_.msPerTick = static_cast<float>(1000.0 * kTick / sampleRate);
        shared_.params.prepare(sampleRate);
        shared_.controllers.prepare(sampleRate);
        for (auto& v : pool_.voices)
            for (auto& note : v.cores) note.prepare();
        reset();
    }

    void setState(const Json& state, const DeviceHost& host) override {
        const std::lock_guard<std::mutex> lock(loading_);
        const Json& s = state.is_object() ? state : emptyState();
        const std::string name = text(s, "sample");
        const auto reverse = s.find("reverse");
        const bool reversed = reverse != s.end() && reverse->is_boolean() && reverse->get<bool>();

        AudioDataPtr audio;
        if (name.empty()) audio = builtInTone();
        else if (const auto id = MediaId::parse(name)) { if (host.loadMedia) audio = host.loadMedia(*id); }
        else if (host.loadFile) audio = host.loadFile(name);
        if (audio && (audio->numChannels() == 0 || audio->frames() == 0)) audio = nullptr;
        if (!audio && host.report) host.report("Sampler: cannot play \"" + name + "\". The file is missing or not an audio file.");

        // Moving a loop point must not prepare the whole recording again.
        if (!audio) sample_ = nullptr;
        else if (!sample_ || sample_->recording() != audio.get() || sample_->reversed() != reversed) sample_ = SampleData::build(audio, reversed);

        auto next = std::make_unique<Program>();
        next->serial = ++serial_;
        next->sample = sample_;
        next->root = number(s, "root", 60.0, 0.0, 127.0);
        if (sample_) describe(*next, s);
        length_.store(sample_ ? sample_->frames() / sample_->sampleRate() : 0.0, std::memory_order_relaxed);

        // Notes may still play from the program in use and from those that were published after it.
        const std::uint32_t inUse = inUse_.load(std::memory_order_acquire);
        recent_.erase(std::remove_if(recent_.begin(), recent_.end(), [&](const auto& r) { return r.first < inUse; }), recent_.end());
        for (const auto& r : recent_) next->keepAlive.push_back(r.second);
        for (const auto& data : {next->sample, next->cycles})
            if (data) recent_.emplace_back(serial_, data);
        programs_.publish(std::move(next));
    }

    void setParam(int index, float value) override {
        shared_.params.set(index, value);
        if (index == static_cast<int>(P::release)) release_.store(0.001 * value, std::memory_order_relaxed);
        if (index == static_cast<int>(P::oneShot)) oneShot_.store(value >= 0.5f, std::memory_order_relaxed);
    }
    double tailSeconds() const noexcept override { return oneShot_.load(std::memory_order_relaxed) ? length_.load(std::memory_order_relaxed) : release_.load(std::memory_order_relaxed); }

    void reset() noexcept override {
        pool_.killAll();
        for (auto& v : pool_.voices) v.reset();
        shared_.controllers.reset();
        shared_.lastPitch = -1.0f;
        clock_.reset();
        dip_.reset();
        structured_ = false;
    }

    void process(const ProcessInfo& info, EventBuffer& events, float* left, float* right) noexcept override {
        takeProgram();
        clock_.run(
            events, info.frames, [&] { return pool_.activeCount() == 0; }, [&](int) { tick(); },
            [&](const Event& e) {
                shared_.framesToTick = clock_.framesToNextTick();
                shared_.controllers.handle(e);
                pool_.handle(e);
                if (e.type == Event::Type::allNotesOff) endOneShots();
            },
            [&](int at, int n) { render(left + at, right + at, n); });
        publishVisuals(visuals, left, right, info.frames, pool_.activeCount());
        for (std::size_t i = 0; i < visuals.values.size(); ++i) {
            const auto& cores = pool_.voices[i].cores;
            const auto playing = std::max_element(cores.begin(), cores.end(), [](const SampleNote& a, const SampleNote& b) { return a.loudness() < b.loudness(); });
            visuals.values[i].store(playing->active() ? static_cast<float>(playing->place()) : -1.0f, std::memory_order_relaxed);
        }
    }

private:
    static const Json& emptyState() {
        static const Json empty = Json::object();
        return empty;
    }

    // Start, end, loop and slices in frames of the recording. Fractions in the state count from the start of
    // the file, also when it plays backwards.
    void describe(Program& p, const Json& s) const {
        const SampleData& data = *p.sample;
        const double frames = data.frames(), shortest = std::min(frames, 32.0);
        const auto range = [&](double from, double to) {
            if (from > to) std::swap(from, to);
            Region r;
            r.data = &data;
            r.start = (data.reversed() ? 1.0 - to : from) * frames;
            r.end = (data.reversed() ? 1.0 - from : to) * frames;
            if (r.end - r.start < shortest) {
                r.start = std::min(r.start, frames - shortest);
                r.end = r.start + shortest;
            }
            return r;
        };
        const double start = number(s, "start", 0.0, 0.0, 1.0), end = number(s, "end", 1.0, 0.0, 1.0);
        p.once = p.looped = range(start, end);

        const std::string loop = text(s, "loop");
        if (loop == "forward" || loop == "pingpong") {
            Region& r = p.looped;
            const Region seam = range(number(s, "loopStart", std::min(start, end), 0.0, 1.0), number(s, "loopEnd", std::max(start, end), 0.0, 1.0));
            r.loop = loop == "forward" ? LoopMode::forward : LoopMode::pingpong;
            r.loopStart = seam.start;
            r.loopEnd = seam.end;
            r.start = std::min(r.start, r.loopEnd - 1.0);
            if (r.loop == LoopMode::forward && r.loopLength() < kShortLoop) {
                p.cycles = unroll(data, r);
                r.data = p.cycles.get();
            }
        }

        const auto cuts = sliceStarts(s);
        for (std::size_t i = 0; i < cuts.size(); ++i) p.slices.push_back(range(cuts[i], i + 1 < cuts.size() ? cuts[i + 1] : std::max(cuts[i], end)));
    }

    // Audio thread: switches to the newest program, once no note depends on an older one any more.
    void takeProgram() noexcept {
        if (shared_.program)
            for (const auto& v : pool_.voices)
                for (const auto& note : v.cores)
                    if (note.lagsBehind(*shared_.program)) return;
        const Program* next = programs_.current();
        if (next == shared_.program || !next) return;
        for (auto& v : pool_.voices)
            for (auto& note : v.cores) note.follow(*next);
        shared_.program = next;
        inUse_.store(next->serial, std::memory_order_release);
    }

    void tick() noexcept {
        const bool silent = pool_.activeCount() == 0;
        auto& p = shared_.params;
        const bool moving = p.moving();
        p.tick();
        if (silent) p.snap();
        shared_.controllers.tick(silent);
        pool_.setMode(static_cast<Pool::Mode>(p.whole(P::mode)));
        pool_.setPolyphony(p.whole(P::voices));
        if (moving || silent) ++shared_.envelopeVersion;

        const int type = p.whole(P::filterType);
        const bool on = type > 0, steep = p.on(P::filterSlope);
        const auto filter = static_cast<FilterType>(std::max(0, type - 1));
        const bool change = !structured_ || on != shared_.filterOn || filter != shared_.filterType || steep != shared_.steep;
        if (dip_.tick(change, silent)) {
            structured_ = true;
            shared_.filterOn = on;
            shared_.filterType = filter;
            shared_.steep = steep;
            for (auto& v : pool_.voices)
                for (auto& note : v.cores) note.restructure();
        }
        for (auto& v : pool_.voices)
            for (auto& note : v.cores)
                if (note.active()) note.tick();

        output_.tick(p[P::gain], p.percent(P::width), shared_.controllers, dip_.level(), silent);
    }

    // They do not listen to their keys, so the pool cannot release them.
    void endOneShots() noexcept {
        for (auto& v : pool_.voices)
            for (auto& note : v.cores) note.letGo();
    }

    void render(float* left, float* right, int n) noexcept {
        std::fill_n(left, n, 0.0f);
        std::fill_n(right, n, 0.0f);
        for (auto& v : pool_.voices)
            for (auto& note : v.cores)
                if (note.active()) note.render(left, right, n);
        output_.process(left, right, n);
    }

    // ---- Normal threads
    std::mutex loading_;
    std::shared_ptr<const SampleData> sample_;
    std::vector<std::pair<std::uint32_t, std::shared_ptr<const SampleData>>> recent_;      // serial of the program, its data
    std::uint32_t serial_ = 0;
    // ---- Between the threads
    Handover<Program> programs_;
    std::atomic<std::uint32_t> inUse_{0};
    std::atomic<double> release_{0.0}, length_{0.0};    // seconds, for tailSeconds()
    std::atomic<bool> oneShot_{false};
    // ---- Audio thread
    Shared shared_;
    Pool pool_;
    TickClock clock_;
    Dip dip_;
    bool structured_ = false;
    OutputStage output_;
};

// ------------------------------------------------------------------------------------------ parameters
const std::vector<ParamSpec>& paramSpecs() {
    static const std::vector<ParamSpec> specs = [] {
        std::vector<ParamSpec> list(static_cast<std::size_t>(P::count));
        const auto add = [&](P p, ParamSpec spec) { list[static_cast<std::size_t>(p)] = std::move(spec); };
        add(P::tune, ParamSpec::whole("tune", "Tune", "移调", -48, 48, 0, "st").in("Sample", "采样").tip("Transposes the sample in semitones."));
        add(P::fine, ParamSpec::linear("fine", "Fine", "微调", -100, 100, 0, "ct").in("Sample", "采样").tip("Fine tuning in cents."));
        add(P::keyTrack, ParamSpec::percent("key_track", "Key Track", "键盘跟踪", 100).in("Sample", "采样").tip("How much the pitch follows the keys: 100% plays melodies, 0% plays the sample unchanged on every key."));
        add(P::oneShot, ParamSpec::toggle("one_shot", "One Shot", "单次触发", false).in("Sample", "采样").tip("Plays the sample to its end without looping, no matter how short the note is: for drums and vocal phrases."));
        auto fade = ParamSpec::linear("loop_fade", "Loop Fade", "循环淡化", 0, 1000, 10, "ms");
        fade.curve = ParamSpec::Curve::square;
        add(P::loopFade, std::move(fade).in("Sample", "采样").tip("Length of the crossfade that hides the seam of a loop."));

        add(P::filterType, ParamSpec::choice("filter_type", "Filter", "滤波器", {"off", "low pass", "band pass", "high pass", "notch", "ladder"}, 0, {"关", "低通", "带通", "高通", "陷波", "梯形"}).in("Filter", "滤波").tip("Kind of filter; off leaves the sample untouched."));
        add(P::filterSlope, ParamSpec::choice("filter_slope", "Slope", "斜率", {"12 dB", "24 dB"}, 0).in("Filter", "滤波").tip("Steepness of the filter per octave."));
        add(P::cutoff, ParamSpec::freq("cutoff", "Cutoff", "截止频率", 20, 20000, 8000).in("Filter", "滤波").tip("Corner frequency of the filter before envelope, keys and velocity."));
        add(P::resonance, ParamSpec::percent("resonance", "Resonance", "共振", 10).in("Filter", "滤波").tip("Emphasises the cutoff frequency."));
        add(P::drive, ParamSpec::percent("drive", "Drive", "过载", 0).in("Filter", "滤波").tip("Saturation in the filter: thicker, louder harmonics."));
        add(P::filterKey, ParamSpec::percent("filter_key", "Key Track", "键盘跟踪", 0).in("Filter", "滤波").tip("How much the cutoff follows the played note."));
        add(P::filterEnv, ParamSpec::linear("filter_env", "Env", "包络量", -96, 96, 0, "st").in("Filter", "滤波").tip("How far the filter envelope moves the cutoff, in semitones; negative closes the filter."));
        add(P::filterVelocity, ParamSpec::percent("filter_velocity", "Velocity", "力度", 0).in("Filter", "滤波").tip("Softer notes sound darker: at 100% the softest note is four octaves darker."));

        add(P::filterAttack, ParamSpec::time("filter_attack", "Attack", "起音", 0.5, 10000, 1).in("Filter Env", "滤波包络").tip("Time the filter envelope takes to rise."));
        add(P::filterDecay, ParamSpec::time("filter_decay", "Decay", "衰减", 5, 20000, 800).in("Filter Env", "滤波包络").tip("Time the filter envelope takes to fall to the sustain level."));
        add(P::filterSustain, ParamSpec::percent("filter_sustain", "Sustain", "延音", 0).in("Filter Env", "滤波包络").tip("Where the filter envelope stays while the key is held."));
        add(P::filterRelease, ParamSpec::time("filter_release", "Release", "释音", 5, 20000, 400).in("Filter Env", "滤波包络").tip("Time the filter envelope takes to fall to zero after the key is released."));
        add(P::attack, ParamSpec::time("attack", "Attack", "起音", 0.1, 10000, 0.3).in("Amp Env", "音量包络").tip("Time the volume takes to rise; keep it short for drums, long for pads."));
        add(P::decay, ParamSpec::time("decay", "Decay", "衰减", 5, 20000, 2000).in("Amp Env", "音量包络").tip("Time the volume takes to fall to the sustain level."));
        add(P::sustain, ParamSpec::percent("sustain", "Sustain", "延音", 100).in("Amp Env", "音量包络").tip("Volume while the key is held; 100% keeps the natural course of the sample."));
        add(P::release, ParamSpec::time("release", "Release", "释音", 5, 20000, 180).in("Amp Env", "音量包络").tip("Time the volume takes to fall to zero after the key is released."));

        add(P::mode, ParamSpec::choice("mode", "Mode", "模式", {"poly", "mono", "legato"}, 0, {"复音", "单音", "连音"}).in("Voice", "演奏").tip("Poly plays chords; mono one note at a time (each note cuts the one before); legato slides overlapping notes without a new attack."));
        add(P::voices, ParamSpec::whole("voices", "Voices", "复音数", 1, kMaxVoices, 16).in("Voice", "演奏").tip("Most notes that sound at the same time in poly mode."));
        auto glide = ParamSpec::linear("glide", "Glide", "滑音", 0, 2000, 0, "ms");
        glide.curve = ParamSpec::Curve::square;
        add(P::glide, std::move(glide).in("Voice", "演奏").tip("Time to slide from the previous note to the new one."));
        add(P::bendRange, ParamSpec::whole("bend_range", "Bend", "弯音范围", 0, 24, 2, "st").in("Voice", "演奏").tip("Range of the pitch wheel in both directions."));
        add(P::wheelVibrato, ParamSpec::linear("wheel_vibrato", "Vibrato", "调制轮颤音", 0, 100, 30, "ct").in("Voice", "演奏").tip("Depth of the vibrato that the modulation wheel adds."));
        add(P::velocity, ParamSpec::percent("velocity", "Velocity", "力度", 70).in("Voice", "演奏").tip("How much the volume depends on how hard a note is played."));
        add(P::width, ParamSpec::percent("width", "Width", "立体声宽度", 100, 0, 200).in("Output", "输出").tip("Stereo width: 0% mono, 100% as recorded, 200% extra wide."));
        add(P::gain, ParamSpec::db("gain", "Gain", "增益", -36, 24, -6).in("Output", "输出").tip("Output level of the instrument."));
        return list;
    }();
    return specs;
}

std::vector<DevicePreset> presets() {
    const std::string keys = "Melodic", keysZh = "旋律", drums = "Drums", drumsZh = "鼓组", texture = "Texture", textureZh = "氛围";
    return {
        makePreset("Natural", "原声", keys, keysZh, {}),
        makePreset("Soft Keys", "柔和琴键", keys, keysZh, {{"filter_type", 1}, {"cutoff", 3200}, {"filter_key", 40}, {"filter_env", 14}, {"filter_decay", 900}, {"filter_velocity", 40}, {"attack", 3}, {"release", 500}, {"gain", -5.5}}),
        makePreset("Pluck", "拨奏", keys, keysZh, {{"filter_type", 1}, {"filter_slope", 1}, {"cutoff", 700}, {"resonance", 18}, {"filter_env", 44}, {"filter_decay", 700}, {"filter_key", 50}, {"decay", 1800}, {"sustain", 0}, {"release", 600}, {"gain", -4.5}}),
        makePreset("Mono Lead", "单音主音", keys, keysZh, {{"mode", 1}, {"glide", 70}, {"filter_type", 5}, {"filter_slope", 1}, {"cutoff", 5000}, {"drive", 25}, {"resonance", 20}, {"release", 120}, {"gain", -3}}),
        makePreset("Sub Octave", "低八度", keys, keysZh, {{"tune", -12}, {"filter_type", 5}, {"filter_slope", 1}, {"cutoff", 1400}, {"drive", 35}, {"mode", 1}, {"release", 120}, {"gain", -3}}),
        makePreset("Drum Hit", "单发鼓", drums, drumsZh, {{"one_shot", 1}, {"attack", 0.1}, {"velocity", 90}, {"voices", 8}}),
        makePreset("Tight Drum", "短促鼓", drums, drumsZh, {{"one_shot", 1}, {"attack", 0.1}, {"decay", 420}, {"sustain", 0}, {"velocity", 90}, {"voices", 4}}),
        makePreset("Loop Slicer", "循环切片", drums, drumsZh, {{"release", 40}, {"velocity", 80}, {"key_track", 0}}),
        makePreset("Dusty Tape", "旧磁带", texture, textureZh, {{"fine", -18}, {"filter_type", 2}, {"cutoff", 900}, {"resonance", 0}, {"drive", 55}, {"wheel_vibrato", 45}, {"attack", 6}, {"release", 350}, {"gain", -7}}),
        makePreset("Slow Pad", "缓慢铺底", texture, textureZh, {{"attack", 450}, {"release", 2600}, {"loop_fade", 300}, {"filter_type", 1}, {"cutoff", 2600}, {"filter_env", 12}, {"filter_attack", 1600}, {"filter_sustain", 80}, {"width", 140}, {"gain", -4}}),
        makePreset("Telephone", "电话音", texture, textureZh, {{"filter_type", 2}, {"filter_slope", 1}, {"cutoff", 1500}, {"resonance", 25}, {"drive", 40}, {"width", 0}, {"gain", 3.5}}),
    };
}

}  // namespace

DeviceSpec samplerSpec() {
    DeviceSpec d;
    d.type = "sampler";
    d.name = "Sampler";
    d.nameZh = "采样器";
    d.kind = DeviceKind::instrument;
    d.category = "Sampler";
    d.categoryZh = "采样";
    d.icon = "waveform";
    d.help = "Plays any audio file as an instrument: transposed over the keyboard with loops, or cut into slices that lie on the keys from C2 (36) upwards. "
             "Good for one-shots, vocal chops, drum loops and instruments made from recordings. Without a sample it plays a soft built-in pluck.";
    d.params = paramSpecs();
    d.presets = presets();
    d.stateHelp = "{\"sample\": media id (\"f4\") or absolute file path, empty = built-in tone; \"root\": MIDI note at which the sample plays at its own pitch (default 60); "
                  "\"start\", \"end\": part that is played, as fractions 0..1 of the file; \"loop\": \"off\" | \"forward\" | \"pingpong\"; \"loopStart\", \"loopEnd\": looped part as fractions (default: start, end); "
                  "\"reverse\": true plays backwards; \"slices\": sorted list of fractions, each is the start of a slice and lies on its own key from 36 upwards, at its own pitch (default: none)}";
    d.noteNames = [](const Json& state) {
        std::vector<std::pair<int, std::string>> names;
        const std::size_t count = sliceStarts(state).size();
        for (std::size_t i = 0; i < count; ++i) names.emplace_back(kFirstSliceKey + static_cast<int>(i), "Slice " + std::to_string(i + 1));
        return names;
    };
    d.create = [] { return std::make_unique<Sampler>(); };
    return d;
}

}  // namespace bitlody::analog
