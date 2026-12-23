#include "engine/ClipAudio.h"

#include "engine/Stretch.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>
#include <tuple>

namespace bitlody::engine {

namespace {

constexpr double kLongestCopy = 600.0;                  // seconds; of longer recordings only the part in use is stretched
constexpr double kRetryAfter = 3.0;                     // seconds, for files that could not be read
constexpr std::int64_t kMostUnused = 256 << 20;         // bytes kept for undo and for clips that come back
constexpr double kMargin = 0.05;                        // seconds rendered beyond the end of a part

double now() noexcept { return juce::Time::getMillisecondCounterHiRes() * 0.001; }

std::int64_t bytesOf(const AudioData& audio) noexcept { return audio.frames() * audio.numChannels() * static_cast<std::int64_t>(sizeof(float)); }

// The tempo between two song positions, counted from the first one. A single point when it is constant.
std::vector<TempoPoint> tempoBetween(const Project& p, const TempoMap& map, Tick start, Tick end) {
    auto next = std::upper_bound(p.tempo.begin(), p.tempo.end(), start, [](Tick t, const TempoPoint& x) { return t < x.pos; });
    std::vector<TempoPoint> out{{0, map.bpmAt(static_cast<double>(start)), next != p.tempo.begin() && next != p.tempo.end() && (next - 1)->ramp}};
    for (; next != p.tempo.end() && next->pos < end; ++next) out.push_back({next->pos - start, next->bpm, next->ramp && next + 1 != p.tempo.end()});
    if (out.back().ramp) out.push_back({end - start, map.bpmAt(static_cast<double>(end)), false});
    if (std::all_of(out.begin(), out.end(), [&](const TempoPoint& x) { return x.bpm == out.front().bpm; })) out = {{0, out.front().bpm, false}};
    return out;
}

AudioDataPtr backwards(const AudioData& audio) {
    auto out = std::make_shared<AudioData>(audio);
    for (auto& channel : out->channels) std::reverse(channel.begin(), channel.end());
    return out;
}

}  // namespace

bool ClipAudio::Key::operator<(const Key& other) const noexcept { return std::tie(media, file, semitones, speed, part) < std::tie(other.media, other.file, other.semitones, other.speed, other.part); }

std::vector<double> ClipAudio::Part::key() const {
    std::vector<double> k{offsetSeconds, bpm, reversed ? 1.0 : 0.0, static_cast<double>(length)};
    for (const auto& t : tempo) k.insert(k.end(), {static_cast<double>(t.pos), t.bpm, t.ramp ? 1.0 : 0.0});
    return k;
}

ClipAudio::ClipAudio(Loader load, int threads, juce::Thread::Priority priority) : load_(std::move(load)), background_("Bitlody clips", threads, priority) {}

ClipAudio::~ClipAudio() { clear(); }

void ClipAudio::begin() {
    const std::lock_guard lock(mutex_);
    ++pass_;
}

void ClipAudio::end() {
    const std::lock_guard lock(mutex_);
    std::vector<std::pair<std::uint64_t, Key>> unused;
    std::int64_t bytes = 0;
    for (auto it = entries_.begin(); it != entries_.end();) {
        Entry& e = *it->second;
        const bool wanted = e.pass == pass_;
        if (!wanted && (!e.done || !e.audio)) {
            e.cancelled = true;
            it = entries_.erase(it);
            continue;
        }
        // Clips that did not change are not asked for again. What they play is held by the plan as well.
        if (!wanted && e.audio.use_count() == 1) {
            unused.emplace_back(e.pass, it->first);
            bytes += bytesOf(*e.audio);
        }
        ++it;
    }
    std::sort(unused.begin(), unused.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [pass, key] : unused) {
        if (bytes <= kMostUnused) break;
        const auto it = entries_.find(key);
        bytes -= bytesOf(*it->second->audio);
        entries_.erase(it);
    }
}

void ClipAudio::clear() {
    const std::lock_guard lock(mutex_);
    for (auto& [key, entry] : entries_) entry->cancelled = true;
    entries_.clear();
}

void ClipAudio::wait(const std::atomic<bool>* cancelled) {
    if (cancelled == nullptr) {
        background_.wait();
        return;
    }
    while (background_.busy()) {
        if (*cancelled) {
            clear();
            background_.wait();
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

std::vector<MediaId> ClipAudio::unreadable() const {
    const std::lock_guard lock(mutex_);
    std::vector<MediaId> out;
    for (const auto& [key, entry] : entries_)
        if (key.isOriginal() && entry->done && !entry->audio) out.push_back(key.media);
    return out;
}

// Returns what is there, and starts to prepare what is not.
AudioDataPtr ClipAudio::request(Key key, const Media& media, const Part* part) {
    const std::lock_guard lock(mutex_);
    EntryPtr& entry = entries_[key];
    if (entry && entry->done && !entry->audio && now() - entry->finishedAt > kRetryAfter) entry.reset();
    const bool isNew = !entry;
    if (isNew) entry = std::make_shared<Entry>();
    entry->pass = pass_;
    if (isNew) {
        const bool original = key.isOriginal();     // first: they are quick, and everything else needs them
        background_.add([this, entry = entry, key = std::move(key), media, part = part != nullptr ? *part : Part{}] { make(entry, key, media, part); }, original);
    }
    return entry->audio;
}

void ClipAudio::make(const EntryPtr& entry, const Key& key, const Media& media, const Part& part) {
    if (entry->cancelled) return;
    AudioDataPtr audio;
    try {
        audio = key.isOriginal() ? load_(media) : shifted(key, media, part, entry->cancelled);
    } catch (const std::bad_alloc&) {
        audio = nullptr;            // counts as unreadable
    }
    if (audio && (audio->numChannels() == 0 || audio->frames() == 0)) audio = nullptr;
    {
        const std::lock_guard lock(mutex_);
        if (entry->cancelled) return;
        entry->audio = std::move(audio);
        entry->done = true;
        entry->finishedAt = now();
    }
    if (arrived) arrived();
}

AudioDataPtr ClipAudio::shifted(const Key& key, const Media& media, const Part& part, const std::atomic<bool>& cancelled) const {
    StretchRequest request;
    request.source = load_(media);
    if (!request.source || request.source->frames() == 0) return nullptr;
    request.semitones = key.semitones;
    const double rate = request.source->sampleRate;
    const auto size = static_cast<double>(request.source->frames());
    if (key.part.empty()) {
        request.frames = static_cast<std::int64_t>(std::ceil(size / key.speed));
        request.sourceAt = [speed = key.speed](std::int64_t frame) { return static_cast<double>(frame) * speed; };
        return stretchAudio(request, cancelled);
    }
    if (part.reversed) request.source = backwards(*request.source);
    const double begin = part.reversed ? size - part.offsetSeconds * rate : part.offsetSeconds * rate, perTick = rate * 60.0 / part.bpm / static_cast<double>(kTicksPerBeat);
    const TempoMap tempo(part.tempo, {});
    const double ticks = std::clamp((size - begin) / perTick, 0.0, static_cast<double>(part.length));
    request.frames = static_cast<std::int64_t>(std::ceil((tempo.ticksToSeconds(ticks) + kMargin) * rate));
    request.sourceAt = [&](std::int64_t frame) { return begin + tempo.secondsToTicks(static_cast<double>(frame) / rate) * perTick; };
    return stretchAudio(request, cancelled);
}

ClipSource ClipAudio::source(const Clip& clip, const Project& project, const SongTime& time) {
    ClipSource out;
    const AudioContent& a = clip.audio;
    const Media* media = project.findMedia(a.media);
    if (media == nullptr) return out;
    const auto original = request({a.media, media->file, 0.0, 1.0, {}}, *media, nullptr);
    if (!original) return out;

    // How the original has to be read. Backwards, the frame in front of the offset is the first one.
    const double rate = original->sampleRate, direction = a.reversed ? -1.0 : 1.0;
    const auto readFrom = [&](double seconds) { return seconds * rate - (a.reversed ? 1.0 : 0.0); };
    const double normal = direction * rate / time.sampleRate;
    const bool synced = a.stretch != StretchMode::off && a.bpm > 0.0;
    const auto tempo = synced ? tempoBetween(project, time.map, clip.start, clip.end()) : std::vector<TempoPoint>{};
    const double speed = synced ? tempo.front().bpm / a.bpm : 1.0;      // when the tempo is constant
    out.audio = original;
    out.position = readFrom(a.offsetSeconds);
    out.step = normal * speed;
    if (tempo.size() > 1) {
        out.followsTempo = true;
        out.perTick = direction * rate * 60.0 / a.bpm / static_cast<double>(kTicksPerBeat);
        out.step = normal * std::max_element(tempo.begin(), tempo.end(), [](const auto& x, const auto& y) { return x.bpm < y.bpm; })->bpm / a.bpm;
    }
    const bool stretched = a.stretch == StretchMode::stretch && synced && (tempo.size() > 1 || std::abs(speed - 1.0) > 1.0e-9);
    if (!stretched && a.semitones == 0.0) return out;

    if (!stretched) {
        // The same length at another pitch takes the place of the original.
        if (auto copy = request({a.media, media->file, a.semitones, 1.0, {}}, *media, nullptr)) out.audio = std::move(copy);
        else out.provisional = true;
        return out;
    }
    const bool whole = tempo.size() == 1 && original->seconds() / speed <= kLongestCopy;
    AudioDataPtr copy;
    if (whole) {
        copy = request({a.media, media->file, a.semitones, speed, {}}, *media, nullptr);
    } else {
        const Part part{a.offsetSeconds, a.bpm, a.reversed, clip.length, tempo};
        copy = request({a.media, media->file, a.semitones, 1.0, part.key()}, *media, &part);
    }
    if (!copy) {
        out.provisional = true;
        return out;
    }
    out.audio = std::move(copy);
    out.position = whole ? readFrom(a.offsetSeconds / speed) : 0.0;
    out.step = whole ? normal : std::abs(normal);       // a part is already the right way round
    out.followsTempo = false;
    out.perTick = 0.0;
    return out;
}

}  // namespace bitlody::engine
