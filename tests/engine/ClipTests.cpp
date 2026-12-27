// Audio clips: alignment, fades, speed and pitch.
#include "EngineRig.h"
#include "core/Edit.h"
#include "support/NoAlloc.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <random>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;
using namespace bitlody::engine;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

constexpr int kBeat = 24000;        // frames at 120 bpm

// Recordings that exist only in memory.
class Shelf {
public:
    MediaId add(Project& p, AudioData audio, double bpm = 0.0) {
        Media m;
        m.id = p.makeId<MediaId>();
        m.name = "take";
        m.file = "take" + m.id.str() + ".wav";
        m.sampleRate = audio.sampleRate;
        m.channels = audio.numChannels();
        m.frames = audio.frames();
        m.bpm = bpm;
        p.media.push_back(m);
        (*audio_)[m.id] = std::make_shared<const AudioData>(std::move(audio));
        return m.id;
    }
    std::function<AudioDataPtr(const Media&)> loader() const {
        return [audio = audio_](const Media& m) -> AudioDataPtr {
            const auto it = audio->find(m.id);
            return it != audio->end() ? it->second : nullptr;
        };
    }

private:
    std::shared_ptr<std::map<MediaId, AudioDataPtr>> audio_ = std::make_shared<std::map<MediaId, AudioDataPtr>>();
};

AudioData made(int frames, const std::function<double(double)>& at, double rate = 48000.0, int channels = 1) {
    AudioData a = AudioData::silence(channels, frames, rate);
    for (int i = 0; i < frames; ++i)
        for (auto& c : a.channels) c[static_cast<std::size_t>(i)] = static_cast<float>(at(i / rate));
    return a;
}
AudioData sine(double hz, double seconds, double rate = 48000.0) {
    return made(static_cast<int>(seconds * rate), [&](double t) { return 0.5 * std::sin(2.0 * std::numbers::pi * hz * t); }, rate);
}
AudioData noise(int frames) {
    std::mt19937 random(5);
    std::uniform_real_distribution<double> value(-0.9, 0.9);
    AudioData a = made(frames, [&](double) { return value(random); }, 48000.0, 2);
    std::reverse(a.channels[1].begin(), a.channels[1].end());
    return a;
}

TrackId audioTrack(Project& p) { return addTrack(p, TrackType::audio, "Audio"); }

Clip& addAudio(Project& p, TrackId track, MediaId media, double beat, double length) {
    Clip c;
    c.id = p.makeId<ClipId>();
    c.type = ClipType::audio;
    c.start = beatsToTicks(beat);
    c.length = beatsToTicks(length);
    c.audio.media = media;
    p.editTrack(track)->clips.emplace_back(c);
    return *p.editClip(c.id);
}

// Counts the periods of a sine wave between two frames.
double frequencyOf(const std::vector<float>& x, int from, int to, double rate = 48000.0) {
    double first = -1.0, last = -1.0;
    int count = -1;
    for (int i = from + 1; i < to; ++i) {
        const float a = x[static_cast<std::size_t>(i - 1)], b = x[static_cast<std::size_t>(i)];
        if (!(a < 0.0f && b >= 0.0f)) continue;
        last = i - 1 + a / (a - b);
        if (first < 0.0) first = last;
        ++count;
    }
    return count > 0 ? count * rate / (last - first) : 0.0;
}

double rms(const std::vector<float>& x, int from, int to) {
    double sum = 0.0;
    for (int i = from; i < to; ++i) sum += static_cast<double>(x[static_cast<std::size_t>(i)]) * x[static_cast<std::size_t>(i)];
    return std::sqrt(sum / (to - from));
}

// Whether out[at + i] is source[from + i] for `count` frames, bit for bit.
bool sameAudio(const std::vector<float>& out, int at, const std::vector<float>& source, int from, int count) {
    return std::equal(source.begin() + from, source.begin() + from + count, out.begin() + at);
}

}  // namespace

TEST_CASE("A recording is played from the exact sample and unchanged") {
    Project p = emptySong();
    Shelf shelf;
    const AudioData take = noise(60000);
    const auto t = audioTrack(p);
    addAudio(p, t, shelf.add(p, take), 1, 4);           // longer than the recording
    GraphRig rig(p, 48000.0, shelf.loader());
    auto out = rig.play(0, 4 * kBeat);
    CHECK(sameAudio(out.l, kBeat, take.channels[0], 0, 60000));
    CHECK(sameAudio(out.r, kBeat, take.channels[1], 0, 60000));
    CHECK(rms(out.l, 0, kBeat) == 0.0);
    CHECK(rms(out.l, kBeat + 60000, 4 * kBeat) == 0.0);

    // From the middle: a very short fade against the click, then the same.
    out = rig.play(2, kBeat);
    CHECK(out.l[0] == 0.0f);
    CHECK(std::abs(out.l[32]) < std::abs(take.channels[0][kBeat + 32]));
    CHECK(sameAudio(out.l, 64, take.channels[0], kBeat + 64, 20000));
}

TEST_CASE("Only edges inside a recording are smoothed") {
    Project p = emptySong();
    Shelf shelf;
    const auto media = shelf.add(p, made(96000, [](double) { return 0.5; }));
    const auto t = audioTrack(p);
    addAudio(p, t, media, 0, 1).audio.offsetSeconds = 0.5;
    GraphRig rig(p, 48000.0, shelf.loader());
    const auto out = rig.play(0, 2 * kBeat);
    CHECK(out.l[0] == 0.0f);
    CHECK_THAT(out.l[17], WithinAbs(0.25, 0.01));       // 0.7 ms up
    CHECK(out.l[40] == 0.5f);
    CHECK(out.l[kBeat - 140] == 0.5f);
    CHECK_THAT(out.l[kBeat - 65], WithinAbs(0.25, 0.01));   // 2.7 ms down
    CHECK(out.l[kBeat - 1] < 0.01f);
    CHECK(out.l[kBeat] == 0.0f);

    // Split clips sound like the whole.
    Project q = emptySong();
    const auto u = audioTrack(q);
    const AudioData take = noise(48000);
    const auto other = shelf.add(q, take);
    addAudio(q, u, other, 0, 0.7);
    addAudio(q, u, other, 0.7, 0.55).audio.offsetSeconds = 0.35;
    addAudio(q, u, other, 1.25, 0.75).audio.offsetSeconds = 0.625;
    GraphRig split(q, 48000.0, shelf.loader());
    CHECK(sameAudio(split.play(0, 48000).l, 0, take.channels[0], 0, 48000));
}

TEST_CASE("Fades have equal power") {
    Project p = emptySong();
    Shelf shelf;
    const auto media = shelf.add(p, made(480000, [](double) { return 0.5; }));
    const auto a = audioTrack(p), b = audioTrack(p);
    addAudio(p, a, media, 0, 4).audio.fadeOut = beatsToTicks(2);
    addAudio(p, b, media, 2, 4).audio.fadeIn = beatsToTicks(2);
    p.editTrack(a)->pan = -1.0;
    p.editTrack(b)->pan = 1.0;
    GraphRig rig(p, 48000.0, shelf.loader());
    const auto out = rig.play(0, 6 * kBeat);
    for (int i = 0; i <= 2 * kBeat; i += 1000) {
        const auto at = static_cast<std::size_t>(2 * kBeat + i);
        const double l = out.l[at] / (0.5 * std::sqrt(2.0)), r = out.r[at] / (0.5 * std::sqrt(2.0));
        CHECK_THAT(l * l + r * r, WithinAbs(1.0, 1.0e-4));
        CHECK_THAT(r, WithinAbs(std::sin(i / (2.0 * kBeat) * std::numbers::pi / 2.0), 1.0e-4));
    }
}

TEST_CASE("Clip gain and mute") {
    Project p = emptySong();
    Shelf shelf;
    const auto media = shelf.add(p, made(48000, [](double) { return 0.5; }));
    const auto t = audioTrack(p);
    addAudio(p, t, media, 0, 2).audio.gainDb = -6.0;
    addAudio(p, audioTrack(p), media, 0, 2).muted = true;
    GraphRig rig(p, 48000.0, shelf.loader());
    CHECK_THAT(rig.play(0, 1000).l[500], WithinAbs(0.5 * std::pow(10.0, -0.3), 1.0e-6));
}

TEST_CASE("Backwards") {
    Project p = emptySong();
    Shelf shelf;
    const AudioData take = noise(48000);
    auto& clip = addAudio(p, audioTrack(p), shelf.add(p, take), 0, 2);
    clip.audio.reversed = true;
    clip.audio.offsetSeconds = 1.0;                     // the end of the recording is heard first
    GraphRig rig(p, 48000.0, shelf.loader());
    const auto out = rig.play(0, 50000);
    std::vector<float> expected(take.channels[0].rbegin(), take.channels[0].rend());
    CHECK(sameAudio(out.l, 0, expected, 0, 48000));
    CHECK(rms(out.l, 48000, 50000) == 0.0);
}

TEST_CASE("Recordings with another sample rate keep their pitch and gain no aliases") {
    for (const double rate : {44100.0, 32000.0, 96000.0}) {
        Project p = emptySong();
        Shelf shelf;
        addAudio(p, audioTrack(p), shelf.add(p, sine(1000.0, 2.0, rate)), 0, 4);
        GraphRig rig(p, 48000.0, shelf.loader());
        const auto out = rig.play(0, 96000);
        double worst = 0.0;
        for (int i = 1000; i < 95000; ++i) worst = std::max(worst, std::abs(out.l[static_cast<std::size_t>(i)] - 0.5 * std::sin(2.0 * std::numbers::pi * 1000.0 * i / 48000.0)));
        CHECK(worst < 5.0e-5);                          // -80 dB
    }
    Project p = emptySong();
    Shelf shelf;
    addAudio(p, audioTrack(p), shelf.add(p, sine(33000.0, 2.0, 96000.0)), 0, 4);
    GraphRig rig(p, 48000.0, shelf.loader());
    CHECK(rms(rig.play(0, 96000).l, 1000, 95000) < 2.0e-5);
}

TEST_CASE("Tape style follows the tempo, also through a ramp") {
    // The recording holds its own position in seconds, so what is heard shows where it is being read.
    Project p = emptySong();
    p.tempo = {{0, 90.0, false}, {beatsToTicks(4), 90.0, true}, {beatsToTicks(12), 180.0, false}};
    Shelf shelf;
    auto& clip = addAudio(p, audioTrack(p), shelf.add(p, made(48000 * 20, [](double t) { return t / 20.0; })), 1, 15);
    clip.audio.stretch = StretchMode::repitch;
    clip.audio.bpm = 100.0;
    clip.audio.offsetSeconds = 0.6;
    GraphRig rig(p, 48000.0, shelf.loader());
    const TempoMap map(p);
    const auto out = rig.play(0, static_cast<int>(map.ticksToSeconds(static_cast<double>(beatsToTicks(16))) * 48000.0));
    for (double beat = 1.1; beat < 15.9; beat += 0.1) {
        const auto frame = static_cast<std::size_t>(map.ticksToSeconds(beat * 960.0) * 48000.0);
        CHECK_THAT(out.l[frame] * 20.0, WithinAbs(0.6 + (beat - 1.0) * 60.0 / 100.0, 2.0e-4));
    }
}

TEST_CASE("Tape style changes the pitch with the speed") {
    Project p = emptySong(150.0);
    Shelf shelf;
    auto& clip = addAudio(p, audioTrack(p), shelf.add(p, sine(400.0, 4.0)), 0, 8);
    clip.audio.stretch = StretchMode::repitch;
    clip.audio.bpm = 100.0;
    GraphRig rig(p, 48000.0, shelf.loader());
    CHECK_THAT(frequencyOf(rig.play(0, 96000).l, 1000, 95000), WithinRel(600.0, 1.0e-4));
}

TEST_CASE("Stretching keeps the pitch and puts the beats where the song has them") {
    // Short knocks on every beat of 100 bpm over a tone.
    Shelf shelf;
    Project p = emptySong(130.0);
    const auto knocks = made(48000 * 8, [](double t) {
        const double since = std::fmod(t, 0.6);
        return 0.7 * std::sin(2.0 * std::numbers::pi * 1500.0 * since) * std::exp(-since / 0.004);
    });
    auto& clip = addAudio(p, audioTrack(p), shelf.add(p, knocks), 0, 13);
    clip.audio.stretch = StretchMode::stretch;
    clip.audio.bpm = 100.0;
    GraphRig rig(p, 48000.0, shelf.loader());
    const auto out = rig.play(0, 48000 * 6).l;
    const double beat = 60.0 / 130.0 * 48000.0;
    for (int k = 1; k < 12; ++k) {
        // The centre of gravity of the energy around each beat.
        const int from = static_cast<int>((k - 0.4) * beat), to = static_cast<int>((k + 0.4) * beat);
        double energy = 0.0, moment = 0.0;
        for (int i = from; i < to; ++i) {
            const double e = static_cast<double>(out[static_cast<std::size_t>(i)]) * out[static_cast<std::size_t>(i)];
            energy += e;
            moment += e * i;
        }
        CHECK(energy > 1.0);
        CHECK_THAT(moment / energy / 48000.0, WithinAbs(k * 60.0 / 130.0, 0.008));
    }

    for (const auto& [bpm, semitones, expected] : std::vector<std::tuple<double, double, double>>{{130.0, 0.0, 440.0}, {80.0, 0.0, 440.0}, {130.0, 7.0, 659.255}, {100.0, -12.0, 220.0}}) {
        Project q = emptySong(bpm);
        auto& c = addAudio(q, audioTrack(q), shelf.add(q, sine(440.0, 6.0)), 0, 8);
        c.audio.stretch = StretchMode::stretch;
        c.audio.bpm = 100.0;
        c.audio.semitones = semitones;
        GraphRig tone(q, 48000.0, shelf.loader());
        const auto heard = tone.play(0, 48000 * 3).l;
        CHECK_THAT(frequencyOf(heard, 12000, 130000), WithinRel(expected, 0.004));
        CHECK_THAT(rms(heard, 12000, 130000), WithinAbs(0.5 / std::sqrt(2.0), 0.06));
    }
}

TEST_CASE("Stretching follows a tempo that changes") {
    Shelf shelf;
    Project p = emptySong();
    p.tempo = {{0, 100.0, false}, {beatsToTicks(2), 100.0, true}, {beatsToTicks(10), 160.0, false}};
    const auto knocks = made(48000 * 12, [](double t) {
        const double since = std::fmod(t, 0.6);
        return 0.7 * std::sin(2.0 * std::numbers::pi * 1500.0 * since) * std::exp(-since / 0.004);
    });
    auto& clip = addAudio(p, audioTrack(p), shelf.add(p, knocks), 1, 11);
    clip.audio.stretch = StretchMode::stretch;
    clip.audio.bpm = 100.0;
    clip.audio.offsetSeconds = 0.6;
    GraphRig rig(p, 48000.0, shelf.loader());
    const TempoMap map(p);
    const auto secondsAt = [&](double beat) { return map.ticksToSeconds(beat * 960.0); };
    const auto out = rig.play(0, static_cast<int>(secondsAt(12.0) * 48000.0)).l;
    for (int k = 2; k < 12; ++k) {
        const int from = static_cast<int>(secondsAt(k - 0.4) * 48000.0), to = static_cast<int>(secondsAt(k + 0.4) * 48000.0);
        double energy = 0.0, moment = 0.0;
        for (int i = from; i < to; ++i) {
            const double e = static_cast<double>(out[static_cast<std::size_t>(i)]) * out[static_cast<std::size_t>(i)];
            energy += e;
            moment += e * i;
        }
        CHECK(energy > 1.0);
        CHECK_THAT(moment / energy / 48000.0, WithinAbs(secondsAt(k), 0.008));
    }
}

TEST_CASE("Until a stretched copy is there the original is played at the right speed") {
    Shelf shelf;
    Project p = emptySong(130.0);
    auto& clip = addAudio(p, audioTrack(p), shelf.add(p, sine(440.0, 6.0)), 0, 8);
    clip.audio.stretch = StretchMode::stretch;
    clip.audio.bpm = 100.0;
    const Clip model = clip;
    ClipAudio clips(shelf.loader(), 1);
    std::atomic<int> arrivals{0};
    clips.arrived = [&] { ++arrivals; };
    const SongTime time(p, 48000.0);
    const auto ask = [&] {
        clips.begin();
        auto s = clips.source(model, p, time);
        clips.end();
        return s;
    };
    CHECK(ask().audio == nullptr);                      // not even the file has been read
    clips.wait();
    CHECK(arrivals == 1);
    const auto first = ask();
    REQUIRE(first.audio);
    CHECK(first.provisional);
    CHECK_THAT(first.step, WithinAbs(1.3, 1.0e-12));
    clips.wait();
    CHECK(arrivals == 2);
    const auto second = ask();
    CHECK_FALSE(second.provisional);
    CHECK(second.step == 1.0);
    CHECK(second.audio != first.audio);
    CHECK(ask().audio == second.audio);                 // kept
    CHECK(clips.unreadable().empty());
}

TEST_CASE("A file that is missing is silent and does not disturb the others") {
    Shelf shelf;
    Project p = emptySong();
    Media lost;
    lost.id = p.makeId<MediaId>();
    lost.file = "lost.wav";
    p.media.push_back(lost);
    const auto t = audioTrack(p);
    addAudio(p, t, lost.id, 0, 4);
    addAudio(p, audioTrack(p), shelf.add(p, made(96000, [](double) { return 0.25; })), 0, 4);
    addAudio(p, t, MediaId(4711), 0, 4);
    GraphRig rig(p, 48000.0, shelf.loader());
    CHECK(rig.play(0, 1000).l[500] == 0.25f);
}

TEST_CASE("Clips under the loop end are cut without a click") {
    Shelf shelf;
    Project p = emptySong();
    addAudio(p, audioTrack(p), shelf.add(p, made(480000, [](double) { return 0.5; })), 0, 16);
    p.loop = {true, beatsToTicks(1), beatsToTicks(2)};
    GraphRig rig(p, 48000.0, shelf.loader());
    const auto out = rig.play(1, 4 * kBeat).l;
    float step = 0.0f;
    for (std::size_t i = 100; i < out.size(); ++i) step = std::max(step, std::abs(out[i] - out[i - 1]));
    CHECK(step < 0.02f);
    CHECK_THAT(out[kBeat + 32], WithinAbs(0.5, 0.01));  // one fades out while the other fades in
}

TEST_CASE("Editing a clip while it plays crossfades to the new sound") {
    Shelf shelf;
    Project p = emptySong();
    const auto low = shelf.add(p, made(480000, [](double) { return 0.2; })), high = shelf.add(p, made(480000, [](double) { return 0.6; }));
    const auto id = addAudio(p, audioTrack(p), low, 0, 16).id;
    GraphRig rig(p, 48000.0, shelf.loader());
    CHECK(rig.play(0, 5000).l.back() == 0.2f);
    p.editClip(id)->audio.media = high;
    rig.set(p);
    const auto out = rig.run(1000).l;
    CHECK(std::is_sorted(out.begin(), out.end()));
    CHECK(out.front() < 0.22f);
    CHECK(out[100] == 0.6f);
}

TEST_CASE("Audio anchors and loop phase follow the same source on every pass and after a split") {
    Project p = emptySong();
    Shelf shelf;
    const auto track = audioTrack(p);
    const auto source = shelf.add(p, made(96000, [](double t) { return 0.5 * t; }));
    Clip& clip = addAudio(p, track, source, 0, 4);
    clip.audio.offsetSeconds = 0.1;
    const auto id = clip.id;
    REQUIRE(edit::setClipLoop(p, id, true, beatsToTicks(2)));
    REQUIRE(edit::setAudioWarp(p, id, {{beatsToTicks(0.5), beatsToTicks(1)}}));
    GraphRig rig(p, 48000.0, shelf.loader());
    const auto out = rig.play(0.0, kBeat * 4);
    CHECK_THAT(out.l[kBeat / 2], WithinAbs(0.30, 0.0001));
    CHECK_THAT(out.l[2 * kBeat + kBeat / 2], WithinAbs(0.30, 0.0001));
    CHECK_THAT(out.l[2 * kBeat], WithinAbs(0.0, 0.0001));          // smoothed seam
    const auto next = edit::splitClip(p, id, beatsToTicks(1.25));
    REQUIRE(next);
    REQUIRE(p.findClip(*next)->offset == beatsToTicks(1.25));
    GraphRig split(p, 48000.0, shelf.loader());
    const auto after = split.play(0.0, kBeat * 4);
    CHECK(after.l == out.l);
    const auto seek = split.play(2.25, kBeat / 2);
    CHECK_THAT(seek.l[kBeat / 4], WithinAbs(0.30, 0.0001));

    Block block;
    block.sampleRate = 48000.0;
    int allocations = 0;
    {
        const NoAllocScope guard;
        for (int i = 0; i < 10; ++i) {
            split.transport.advance(128, block);
            split.graph.run(*split.plan, block, split.io, split.workers, split.threads);
        }
        allocations = guard.count();
    }
    CHECK(allocations == 0);
}
