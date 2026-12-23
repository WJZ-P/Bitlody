#include "engine/live/Take.h"

#include "engine/media/Peaks.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <utility>

namespace bitlody::engine {

namespace {

constexpr double kRingSeconds = 10.0;       // a disk may be busy with something else for that long
constexpr int kDiskPauseMs = 30;
constexpr double kSaveEvery = 2.0;          // seconds after which the file could be read if the program died

std::unique_ptr<juce::AudioFormatWriter> openWriter(const Take::Track& track, double sampleRate) {
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream>(track.file);
    if (!static_cast<juce::FileOutputStream&>(*stream).openedOk()) return nullptr;
    return juce::WavAudioFormat().createWriterFor(stream, juce::AudioFormatWriterOptions{}
                                                              .withSampleRate(sampleRate)
                                                              .withNumChannels(track.stereo ? 2 : 1)
                                                              .withBitsPerSample(32));
}

bool isRelease(const Event& e) noexcept { return e.type == Event::Type::noteOff || e.type == Event::Type::allNotesOff || e.type == Event::Type::allSoundOff; }

const TrackPlan* findTrack(const Plan& plan, TrackId id) noexcept {
    for (const TrackPlan& t : plan.tracks)
        if (t.state->id == id) return &t;
    return nullptr;
}

}  // namespace

// A ring buffer between the audio thread and the disk.
struct Take::Lane {
    Lane(const Track& t, double sampleRate)
        : track(t), size(static_cast<std::int64_t>(kRingSeconds * sampleRate)), l(static_cast<std::size_t>(size)), r(t.stereo ? static_cast<std::size_t>(size) : 0),
          writer(openWriter(t, sampleRate)), peaks(t.stereo ? 2 : 1, sampleRate), saveEvery(static_cast<std::int64_t>(kSaveEvery * sampleRate)) {}

    // Audio thread. Null pointers mean silence.
    void put(const float* left, const float* right, int frames) noexcept {
        const std::int64_t at = written.load(std::memory_order_relaxed);
        if (full.load(std::memory_order_relaxed)) return;
        if (at + frames - taken.load(std::memory_order_acquire) > size) {
            full.store(true, std::memory_order_relaxed);        // a hole would shift everything behind it
            return;
        }
        copyIn(l, at, left, frames);
        if (track.stereo) copyIn(r, at, right, frames);
        written.store(at + frames, std::memory_order_release);
    }

    // Disk thread
    void save() {
        const std::int64_t end = written.load(std::memory_order_acquire);
        std::int64_t at = taken.load(std::memory_order_relaxed);
        while (at < end) {
            const std::int64_t place = at % size;
            const int n = static_cast<int>(std::min({end - at, size - place, std::int64_t{65536}}));
            const std::array<const float*, 2> audio{l.data() + place, track.stereo ? r.data() + place : nullptr};
            if (ok()) {
                failed = !writer->writeFromFloatArrays(audio.data(), track.stereo ? 2 : 1, n);
                if (!failed) peaks.add(audio[0], audio[1], n);
            }
            at += n;
            taken.store(at, std::memory_order_release);
        }
        if (ok() && peaks.frames() - saved >= saveEvery) {
            writer->flush();
            saved = peaks.frames();
        }
    }
    bool ok() const noexcept { return writer != nullptr && !failed; }

    const Track track;
    const std::int64_t size;
    std::vector<float> l, r;
    std::atomic<std::int64_t> written{0}, taken{0};         // frames since the start
    std::atomic<bool> full{false};
    std::unique_ptr<juce::AudioFormatWriter> writer;        // disk thread from here on
    PeakBuilder peaks;
    const std::int64_t saveEvery;
    std::int64_t saved = 0;
    bool failed = false;

private:
    void copyIn(std::vector<float>& ring, std::int64_t at, const float* from, int frames) const noexcept {
        const auto place = static_cast<std::size_t>(at % size), count = static_cast<std::size_t>(frames), first = std::min(count, ring.size() - place);
        if (from == nullptr) {
            std::memset(ring.data() + place, 0, first * sizeof(float));
            std::memset(ring.data(), 0, (count - first) * sizeof(float));
        } else {
            std::memcpy(ring.data() + place, from, first * sizeof(float));
            std::memcpy(ring.data(), from + first, (count - first) * sizeof(float));
        }
    }
};

class Take::Disk final : public juce::Thread {
public:
    explicit Disk(Take& take) : Thread("Bitlody recording"), take_(take) { startThread(Priority::high); }
    ~Disk() override { stopThread(-1); }
    void run() override {
        while (!threadShouldExit()) {
            save();
            wait(kDiskPauseMs);
        }
        save();         // what came in since then
    }

private:
    void save() {
        Pass pass;
        while (take_.marks_.pop(pass)) take_.passes_.push_back(pass);
        for (const auto& lane : take_.lanes_)
            if (lane) lane->save();
    }
    Take& take_;
};

Take::Take(std::vector<Track> tracks, double sampleRate) : tracks_(std::move(tracks)), sampleRate_(sampleRate) {
    bool audio = false;
    for (const Track& t : tracks_) {
        lanes_.push_back(t.input >= 0 ? std::make_unique<Lane>(t, sampleRate) : nullptr);
        audio |= t.input >= 0;
    }
    if (audio) disk_ = std::make_unique<Disk>(*this);
}

Take::~Take() = default;

// ---------------------------------------------------------------------------------- audio thread
void Take::capture(const Plan& plan, const Block& block, const Graph::Io& io, const Delays& delays, int untilStart) noexcept {
    for (int i = 0; i < block.segmentCount; ++i) {
        const Segment& s = block.segments[static_cast<std::size_t>(i)];
        if (!s.playing || s.loop == 0) continue;
        loopStart_ = block.time->tickAt(s.origin);
        loopEnd_ = block.time->tickAt(s.origin + s.loop);
    }
    collectNotes(plan, block, io, delays.notes, untilStart);
    end_ = heard(block, block.frames, delays.notes, untilStart);

    for (int i = 0; i < block.segmentCount; ++i) {
        const Segment& s = block.segments[static_cast<std::size_t>(i)];
        if (!s.playing || (running_ && !s.jump)) continue;
        running_ = true;
        // The sound of this moment comes in later. When the song was playing already, recording begins with what
        // was heard when it was switched on, because that sound is just arriving.
        const std::int64_t from = std::max(s.origin, s.song - delays.audio);
        if (disk_) marks_.push({captured_ + s.offset + (from + delays.audio - s.song), block.time->tickAt(from)});
    }
    for (const auto& lane : lanes_) {
        if (!lane) continue;
        const auto input = [&](int channel) { return channel < io.inputCount ? io.inputs[channel] : nullptr; };
        lane->put(input(lane->track.input), input(lane->track.input + 1), block.frames);
    }
    captured_ += block.frames;
}

void Take::collectNotes(const Plan& plan, const Block& block, const Graph::Io& io, int delay, int untilStart) noexcept {
    for (int i = 0; i < io.liveCount; ++i) {
        const LiveEvent& e = io.live[i];
        const int frame = e.event.frame - io.liveOffset;
        if (frame < 0 || frame >= block.frames) continue;
        if (e.track != LiveEvent::kByRouting && e.track != LiveEvent::kReleaseLive) continue;      // a note that is only being tried out
        const bool release = e.track == LiveEvent::kReleaseLive || isRelease(e.event);
        const Moment at = heard(block, frame, delay, untilStart);
        for (const Track& t : tracks_) {
            if (t.input >= 0) continue;
            // Releases always count: the routing may have changed while the key was down.
            if (!release) {
                const TrackPlan* running = findTrack(plan, t.id);
                if (running == nullptr || !running->live.accepts(e, io.focus)) continue;
            }
            Message m{t.id.value, e.event, at};
            if (e.track == LiveEvent::kReleaseLive) m.event.type = Event::Type::allNotesOff;
            messages_.push(m);
        }
    }
}

Take::Moment Take::heard(const Block& block, int frame, int delay, int untilStart) const noexcept {
    const Segment* s = &block.segments[0];
    for (int i = 1; i < block.segmentCount && block.segments[static_cast<std::size_t>(i)].offset <= frame; ++i) s = &block.segments[static_cast<std::size_t>(i)];
    const std::int64_t computed = s->song + (s->playing ? frame - s->offset : frame - untilStart);
    std::int64_t position = computed - delay;
    Moment m;
    m.pass = s->pass;
    m.loopStart = loopStart_;
    m.loopEnd = loopEnd_;
    if (s->playing && s->loop > 0 && position < s->origin) {
        m.pass -= static_cast<std::uint32_t>(std::min<std::int64_t>(s->pass, 1 + (s->origin - 1 - position) / s->loop));
        position = s->arriving(computed, delay);
    }
    m.tick = block.time->tickAt(position);
    return m;
}

// -------------------------------------------------------------------------------- message thread
std::vector<Take::Recording> Take::close() {
    disk_.reset();      // writes what is left
    std::vector<Recording> result;
    for (const auto& lane : lanes_) {
        Recording& r = result.emplace_back();
        if (!lane) continue;
        r.complete = lane->ok() && !lane->full.load(std::memory_order_relaxed);
        lane->writer.reset();
        r.frames = lane->peaks.frames();
        r.peaks = lane->peaks.finish();
    }
    return result;
}

}  // namespace bitlody::engine
