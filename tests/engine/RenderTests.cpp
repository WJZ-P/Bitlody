// Rendering songs in the background.
#include "EngineRig.h"
#include "FakePlugins.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;
using Catch::Matchers::WithinAbs;

namespace {

constexpr int kBeat = 24000;        // frames at 120 bpm

// Renders and waits for the result.
Result<RenderResult> render(EngineRig& rig, RenderRequest request) {
    std::optional<Result<RenderResult>> result;
    const auto job = rig.engine.render(std::move(request), [&](Result<RenderResult> r) { result = std::move(r); });
    CHECK_FALSE(result);                        // never from inside of the call
    REQUIRE(waitFor([&] { return result.has_value(); }, 60.0));
    CHECK(job->progress == 1.0f);
    return std::move(*result);
}

RenderRequest range(double from, double to, double tail = 0.0) {
    RenderRequest r;
    r.start = beatsToTicks(from);
    r.end = beatsToTicks(to);
    r.tailSeconds = tail;
    return r;
}

// A song with a bit of everything: groups, sends, sidechains, latency, automation, tempo changes, chance.
Project busySong() {
    Project p = emptySong();
    p.tempo = {{0, 120.0, false}, {beatsToTicks(4), 120.0, true}, {beatsToTicks(8), 150.0, false}};
    p.swing = 0.3;
    std::mt19937 random(11);
    const auto group = addTrack(p, TrackType::group, "Group"), send = addTrack(p, TrackType::fxReturn, "Return");
    addDevice(p, group, "latent", {{"frames", 333}});
    addDevice(p, send, "latent", {{"frames", 1000}});
    for (int i = 0; i < 6; ++i) {
        std::vector<Note> notes;
        for (int k = 0; k < 40; ++k) {
            Note n = note((random() % 56) * 0.25, 0.1 + (random() % 20) * 0.1, 40 + static_cast<int>(random() % 40), 40 + static_cast<int>(random() % 80));
            n.chance = k % 5 == 0 ? 50 : 100;
            notes.push_back(n);
        }
        const auto t = addPart(p, "tone", notes, 14);
        p.editTrack(t)->name = "Part " + std::to_string(i + 1);
        p.editTrack(t)->volumeDb = -6.0;
        p.editTrack(t)->pan = -0.5 + i * 0.2;
        if (i % 2 == 0) p.editTrack(t)->parent = group;
        if (i % 3 == 0) p.editTrack(t)->sends = {{send, -6.0, false, true}};
        if (i == 3) addDevice(p, t, "latent", {{"frames", 1500}});
    }
    AutomationLane lane;
    lane.id = p.makeId<LaneId>();
    lane.target.param = "volume";
    lane.points = {{0, -20.0}, {beatsToTicks(6), 0.0, 0.5}, {beatsToTicks(12), -12.0}};
    p.editTrack(p.tracks[3]->id)->automation.emplace_back(lane);
    p.normalise();
    return p;
}

float loudest(const AudioData& a) {
    float peak = 0.0f;
    for (const auto& c : a.channels)
        for (const float x : c) peak = std::max(peak, std::abs(x));
    return peak;
}

}  // namespace

TEST_CASE("A render is what playback sounds like, bit for bit") {
    EngineRig rig(busySong());
    auto request = range(0, 14, 1.0);
    const auto first = render(rig, request);
    REQUIRE(first);
    CHECK(first->warnings.empty());
    CHECK(first->mix.sampleRate == 48000.0);
    CHECK(first->elapsedSeconds > 0.0);
    CHECK(loudest(first->mix) > 0.1f);
    const auto length = static_cast<std::size_t>(std::llround(TempoMap(rig.document.project()).ticksToSeconds(static_cast<double>(beatsToTicks(14))) * 48000.0));
    CHECK(first->mix.channels[0].size() >= length);
    const auto second = render(rig, request);
    REQUIRE(second);
    CHECK(first->mix.channels == second->mix.channels);

    const int latency = static_cast<int>(std::lround(rig.engine.latencyMs() * 48.0));
    CHECK(latency == 1500 + 1000);
    rig.engine.play();
    const auto live = rig.run(static_cast<int>(length) + latency);
    std::vector<float> l(live.l.begin() + latency, live.l.end()), r(live.r.begin() + latency, live.r.end());
    CHECK(std::equal(l.begin(), l.end(), first->mix.channels[0].begin()));
    CHECK(std::equal(r.begin(), r.end(), first->mix.channels[1].begin()));
}

TEST_CASE("Rendering does not disturb playback, and playback not rendering") {
    EngineRig rig(busySong()), quiet(busySong());
    rig.engine.play();
    quiet.engine.play();
    rig.run(10000);
    quiet.run(10000);
    std::optional<Result<RenderResult>> result;
    (void)rig.engine.render(range(0, 14), [&](Result<RenderResult> r) { result = std::move(r); });
    std::vector<float> a, b;
    for (int i = 0; i < 100; ++i) {
        const auto x = rig.run(1000).l, y = quiet.run(1000).l;
        a.insert(a.end(), x.begin(), x.end());
        b.insert(b.end(), y.begin(), y.end());
    }
    CHECK(a == b);
    REQUIRE(waitFor([&] { rig.run(256); return result.has_value(); }, 60.0));
    REQUIRE(*result);
    const auto alone = render(quiet, range(0, 14));
    REQUIRE(alone);
    CHECK((*result)->mix.channels == alone->mix.channels);
}

TEST_CASE("Ranges, the loop and other sample rates") {
    Project p = emptySong();
    addPart(p, "impulse", {note(0, 0.1), note(1, 0.1), note(2, 0.1), note(3, 0.1)}, 4);
    p.loop = {false, beatsToTicks(1), beatsToTicks(3)};
    EngineRig rig(p);
    auto whole = render(rig, range(0, 0));              // to the end of the last clip
    REQUIRE(whole);
    CHECK(whole->mix.frames() == 4 * kBeat);
    CHECK(hits(whole->mix.channels[0]) == std::vector<int>{0, kBeat, 2 * kBeat, 3 * kBeat});
    auto part = render(rig, range(0.5, 2.5));
    REQUIRE(part);
    CHECK(part->mix.frames() == 2 * kBeat);
    CHECK(hits(part->mix.channels[0]) == std::vector<int>{kBeat / 2, kBeat + kBeat / 2});
    RenderRequest loop;
    loop.useLoopRange = true;
    loop.tailSeconds = 0.0;
    loop.sampleRate = 96000.0;
    const auto looped = render(rig, loop);
    REQUIRE(looped);
    CHECK(looped->mix.sampleRate == 96000.0);
    CHECK(looped->mix.frames() == 4 * kBeat);
    CHECK(hits(looped->mix.channels[0]) == std::vector<int>{0, 2 * kBeat});
}

TEST_CASE("Tails are kept as long as they sound") {
    Project p = emptySong();
    addPart(p, "tone", {note(0, 1)}, 1);                // fades out for a few hundredths of a second
    EngineRig rig(p);
    const auto tail = render(rig, range(0, 1, 10.0));
    REQUIRE(tail);
    CHECK(tail->mix.frames() > kBeat + 1000);
    CHECK(tail->mix.frames() < kBeat + 4000);
    CHECK(std::abs(tail->mix.channels[0].back()) > 0.0f);
    const auto cut = render(rig, range(0, 1, 0.0));
    REQUIRE(cut);
    CHECK(cut->mix.frames() == kBeat);

    // Something that never ends is faded out at the very end.
    Project q = emptySong();
    addDevice(q, addPart(q, "impulse", {note(0, 0.1)}, 1), "stateful", {}, {{"level", 0.5}});
    EngineRig endless(q);
    const auto faded = render(endless, range(0, 1, 1.0));
    REQUIRE(faded);
    CHECK(faded->mix.frames() == kBeat + 48000);
    CHECK(faded->mix.channels[0][kBeat + 40000] == 0.5f);
    CHECK_THAT(faded->mix.channels[0][kBeat + 48000 - 2400], WithinAbs(0.25, 0.01));
    CHECK(faded->mix.channels[0].back() == 0.0f);
}

TEST_CASE("Single tracks are rendered through their groups") {
    Project p = emptySong();
    const auto group = addTrack(p, TrackType::group, "Group");
    addDevice(p, group, "gain", {{"gain", -6.0}});
    const auto a = addPart(p, "hold", {note(0, 4)}, 4), b = addPart(p, "hold", {note(0, 4), note(0, 4, 72)}, 4), c = addPart(p, "hold", {note(0, 4)}, 4);
    p.editTrack(a)->parent = group;
    p.editTrack(b)->parent = group;
    p.editTrack(a)->mute = true;                        // who asks for it by name hears it
    p.editTrack(c)->solo = true;
    p.master.edit().volumeDb = -6.0;
    EngineRig rig(p);
    auto request = range(0, 2);
    request.only = {a};
    const auto one = render(rig, request);
    REQUIRE(one);
    const double half = std::pow(10.0, -6.0 / 20.0);
    CHECK_THAT(one->mix.channels[0][5000], WithinAbs(0.125 * half * half, 1.0e-6));
    request.only = {a, b};
    const auto two = render(rig, request);
    REQUIRE(two);
    CHECK_THAT(two->mix.channels[0][5000], WithinAbs(0.375 * half * half, 1.0e-6));
    request.only.clear();                               // the song as it is heard
    const auto all = render(rig, request);
    REQUIRE(all);
    CHECK_THAT(all->mix.channels[0][5000], WithinAbs(0.125 * half, 1.0e-6));
}

TEST_CASE("Stems add up to the mix") {
    Project p = busySong();
    p.editTrack(p.tracks[4]->id)->mute = true;
    EngineRig rig(p);
    auto request = range(0, 14, 1.0);
    request.stems = true;
    const auto result = render(rig, request);
    REQUIRE(result);
    // The group, the return and the parts outside of the group, but not the muted one.
    std::vector<std::string> names;
    for (const auto& [name, audio] : result->stems) names.push_back(name);
    std::sort(names.begin(), names.end());
    CHECK(names == std::vector<std::string>{"Group", "Part 2", "Part 4", "Part 6", "Return"});
    double worst = 0.0;
    for (std::size_t c = 0; c < 2; ++c) {
        for (std::size_t i = 0; i < result->mix.channels[c].size(); ++i) {
            double sum = 0.0;
            for (const auto& [name, audio] : result->stems) sum += audio.channels[c][i];
            worst = std::max(worst, std::abs(sum - result->mix.channels[c][i]));
        }
    }
    CHECK(worst < 1.0e-5);
}

TEST_CASE("Impossible renders are refused with a reason") {
    EngineRig rig;
    const auto empty = render(rig, {});
    REQUIRE_FALSE(empty);
    CHECK(empty.error().code == "out_of_range");
    CHECK(empty.error().message.find("no clips") != std::string::npos);
    rig.edit([](Project& p) { addPart(p, "impulse", {note(0, 1)}, 4); });
    CHECK(render(rig, range(3, 2)).error().code == "out_of_range");
    CHECK(render(rig, range(8, 0)).error().code == "out_of_range");
    auto request = range(0, 1);
    request.sampleRate = 1000.0;
    CHECK(render(rig, request).error().code == "invalid_params");
    request.sampleRate = std::nan("");
    CHECK(render(rig, request).error().code == "invalid_params");
    request = range(0, 1);
    request.only = {TrackId(77)};
    const auto unknown = render(rig, request);
    CHECK(unknown.error().code == "not_found");
    CHECK(unknown.error().message.find("t77") != std::string::npos);
    const auto endless = render(rig, range(0, 900000));
    CHECK(endless.error().code == "out_of_memory");
    CHECK(render(rig, range(0, 1)));                    // and the next one works
}

TEST_CASE("Renders can be cancelled and wait for each other") {
    Project p = busySong();
    EngineRig rig(p);
    std::vector<std::string> done;
    const auto note = [&](const char* name) {
        return [&done, name](Result<RenderResult> r) { done.push_back(name + std::string(r ? ":ok" : ":" + r.error().code)); };
    };
    const auto first = rig.engine.render(range(0, 20000), note("long"));
    const auto second = rig.engine.render(range(0, 2), note("short"));
    const auto third = rig.engine.render(range(0, 2), note("never"));
    third->cancelled = true;
    REQUIRE(waitFor([&] { return first->progress > 0.0f; }));
    CHECK(second->progress == 0.0f);
    first->cancelled = true;
    REQUIRE(waitFor([&] { return done.size() == 3; }, 30.0));
    CHECK(done == std::vector<std::string>{"long:cancelled", "short:ok", "never:cancelled"});
    // The program may end while something is rendered.
    (void)rig.engine.render(range(0, 20000), note("lost"));
    waitFor([] { return false; }, 0.05);
}

TEST_CASE("Renders have plug-ins of their own, and warn about those that are missing") {
    FakePlugins plugins;
    Project p = emptySong();
    const auto t = addPart(p, "hold", {note(0, 4)}, 4);
    p.editTrack(t)->name = "Bass";
    const auto effect = addPlugin(p, t, "effect", "0.5 0.0 Half");
    addPlugin(p, t, "missing");
    Device gone;
    gone.id = p.makeId<DeviceId>();
    gone.type = "theremin";
    gone.name = "Theremin";
    p.editTrack(t)->devices.emplace_back(gone);
    const auto muted = addPart(p, "hold", {note(0, 4)}, 4);
    p.editTrack(muted)->mute = true;
    addPlugin(p, muted, "effect");
    Media lost;
    lost.id = p.makeId<MediaId>();
    lost.name = "Lost take";
    lost.file = "lost.wav";
    p.media.push_back(lost);
    const auto audio = addTrack(p, TrackType::audio, "Audio");
    Clip clip;
    clip.id = p.makeId<ClipId>();
    clip.type = ClipType::audio;
    clip.length = beatsToTicks(4);
    clip.audio.media = lost.id;
    p.editTrack(audio)->clips.emplace_back(clip);

    Engine::Options options;
    options.createPlugin = plugins.factory();
    EngineRig rig(p, options);
    rig.run(500);
    CHECK(plugins.created == 2);
    auto* live = plugins.newest;
    // What the user did in the window of the plug-in is heard, although the song does not know it yet.
    static_cast<FakePlugin*>(rig.engine.plugin(effect))->preset = "Tweaked";
    const auto result = render(rig, range(0, 2));
    REQUIRE(result);
    CHECK_THAT(result->mix.channels[0][5000], WithinAbs(0.0625, 1.0e-6));
    CHECK(plugins.created == 3);                        // not the one on the muted track
    CHECK(plugins.newest != live);
    CHECK(FakePlugin::alive == 2);
    CHECK(rig.document.project().findDevice(effect)->pluginState->find("Tweaked") != std::string::npos);
    REQUIRE(result->warnings.size() == 3);
    CHECK(result->warnings[0].find("\"missing\" on \"Bass\" was left out") != std::string::npos);
    CHECK(result->warnings[1].find("Theremin") != std::string::npos);
    CHECK(result->warnings[2].find("Lost take") != std::string::npos);
    REQUIRE(result->warningsZh.size() == 3);                                // the same, one for one
    CHECK(result->warningsZh[1].find("Theremin") != std::string::npos);
    CHECK(result->warningsZh[2].find("Lost take") != std::string::npos);
    CHECK(rig.engine.deviceStatus(effect).state == DeviceState::ready);
}

TEST_CASE("Rendering waits for recordings and their stretched copies") {
    const TempFolder folder;
    AudioData tone = AudioData::silence(1, 48000 * 4, 48000.0);
    for (std::size_t i = 0; i < tone.channels[0].size(); ++i) tone.channels[0][i] = static_cast<float>(0.5 * std::sin(2.0 * std::numbers::pi * 440.0 * static_cast<double>(i) / 48000.0));
    Project p = emptySong(90.0);
    const auto t = addTrack(p, TrackType::audio, "Audio");
    EngineRig rig(p);
    rig.engine.media().setFolder(folder / "Media", false);
    const auto stored = rig.engine.media().store(tone, "tone");
    REQUIRE(stored);
    rig.edit([&](Project& q) {
        Media m = *stored;
        m.id = q.makeId<MediaId>();
        q.media.push_back(m);
        Clip clip;
        clip.id = q.makeId<ClipId>();
        clip.type = ClipType::audio;
        clip.length = beatsToTicks(6);
        clip.audio.media = m.id;
        clip.audio.bpm = 100.0;
        clip.audio.stretch = StretchMode::stretch;
        clip.audio.semitones = 12.0;
        q.editTrack(t)->clips.emplace_back(clip);
    });
    const auto result = render(rig, range(0, 6));
    REQUIRE(result);
    CHECK(result->warnings.empty());
    int crossings = 0;
    const auto& out = result->mix.channels[0];
    for (std::size_t i = 24001; i < 120000; ++i) crossings += out[i - 1] < 0.0f && out[i] >= 0.0f;
    CHECK_THAT(crossings / 2.0, WithinAbs(880.0, 8.0));
    // The same as playback, once that has everything as well.
    rig.engine.play();
    const auto live = rig.run(100000);
    CHECK(std::equal(live.l.begin(), live.l.end(), out.begin()));
}

TEST_CASE("frozen playback and offline output use the render without starting the original plug-in") {
    FakePlugins plugins;
    Project p = emptySong();
    const auto track = addTrack(p);
    const auto device = addPlugin(p, track, "synth", "0.8 0.1 Pad");
    Engine::Options options;
    options.createPlugin = plugins.factory();
    EngineRig rig(p, options);
    REQUIRE(plugins.created == 1);
    const auto source = *rig.document.project().findDevice(device)->pluginState;
    AudioData cache = AudioData::silence(2, 48000, 48000);
    for (auto& channel : cache.channels) std::fill(channel.begin(), channel.end(), 0.25f);
    auto file = rig.engine.media().store(cache, "Frozen");
    REQUIRE(file);
    rig.edit([&](Project& song) {
        file->id = song.makeId<MediaId>();
        song.media.push_back(*file);
        song.editTrack(track)->frozenMedia = file->id;
    });
    CHECK(rig.engine.plugin(device) == nullptr);
    rig.engine.playFrom(0);
    const auto actual = rig.run(8192);
    CHECK_THAT(actual.l.back(), WithinAbs(0.25, 0.00001));
    const auto offline = render(rig, range(0, 1));
    REQUIRE(offline);
    CHECK(offline->warnings.empty());
    CHECK_THAT(offline->mix.channels.front().at(5000), WithinAbs(0.25, 0.00001));
    CHECK(plugins.created == 1);
    REQUIRE(rig.document.undo());
    REQUIRE(rig.engine.plugin(device) != nullptr);
    CHECK(*rig.document.project().findDevice(device)->pluginState == source);
    CHECK_THAT(rig.run(8192).l.back(), WithinAbs(0.8, 0.00001));
}
