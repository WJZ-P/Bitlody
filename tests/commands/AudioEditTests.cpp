// Complete audio edit paths, from CLI parameters through rendered samples and a reopened project.
#include "Rig.h"

#include "core/Edit.h"
#include "core/ProjectJson.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

struct Takes : Rig {
    ClipId a, b;
    Takes() {
        const auto recording = [&](float level) {
            AudioData take = AudioData::silence(1, 48000, 48000);
            std::fill(take.channels[0].begin(), take.channels[0].end(), level);
            return session.engine().media().store(take, "take");
        };
        auto first = recording(0.4f);
        auto second = recording(-0.4f);
        REQUIRE(first);
        REQUIRE(second);
        REQUIRE(session.document().edit({"Recordings"}, [&](Project& p) -> Result<void> {
            edit::NewTrack track;
            track.name = "Voice";
            track.type = TrackType::audio;
            const auto id = edit::addTrack(p, track);
            if (!id) return id.error();
            p.editTrack(*id)->volumeDb = -12.0;  // mixer gain must not be baked into the edit
            first->id = p.makeId<MediaId>();
            second->id = p.makeId<MediaId>();
            p.media = {*first, *second};
            edit::NewAudioClip part;
            part.start = beatsToTicks(1);
            part.length = beatsToTicks(1);
            part.media = first->id;
            part.offsetSeconds = 0.1;
            const auto left = edit::addAudioClip(p, *id, part);
            if (!left) return left.error();
            a = *left;
            p.editClip(a)->audio.fadeIn = 48;
            part.start += part.length;
            part.media = second->id;
            const auto right = edit::addAudioClip(p, *id, part);
            if (!right) return right.error();
            b = *right;
            p.editClip(b)->audio.fadeOut = 80;
            return {};
        }));
    }
    Json clips() const { return Json::array({b.str(), a.str()}); }   // input order must not matter
};

}  // namespace

TEST_CASE("audio joins use a click-free equal-power overlap and one undo restores both takes") {
    Takes rig;
    const Json original = trackToJson(rig.track("Voice"));
    const auto steps = rig.steps();
    const auto joined = rig.ok("audio_join", {{"clip", rig.clips()}, {"crossfade_ms", 50}});
    REQUIRE(rig.steps() == steps + 1);
    REQUIRE(rig.track("Voice").clips.size() == 1);
    CHECK(joined.at("clip") == rig.a.str());
    CHECK(rig.clip(rig.a.str()).start == kTicksPerBeat);
    CHECK(rig.clip(rig.a.str()).length == beatsToTicks(1.9));
    REQUIRE(rig.song().media.size() == 3);
    for (const auto& m : rig.song().media) CHECK(rig.session.engine().media().fileOf(m).existsAsFile());
    const auto audio = rig.session.engine().media().load(rig.song().media.back());
    REQUIRE(audio);
    REQUIRE(audio->frames() == 45600);
    const auto& left = audio->channels.front();
    CHECK(left[2000] == Catch::Approx(0.4).margin(0.0001));
    CHECK(left[22200] == Catch::Approx(0.4 * (std::cos(0.3926990817) - std::sin(0.3926990817))).margin(0.001));
    CHECK(std::abs(left[22800]) < 0.001f);
    CHECK(left[30000] == Catch::Approx(-0.4).margin(0.0001));
    double jump = 0.0;
    for (int i = 21000; i < 25000; ++i) jump = std::max(jump, std::abs(static_cast<double>(left[i] - left[i - 1])));
    CHECK(jump < 0.001);
    auto& doc = rig.session.document();
    REQUIRE(doc.undo());
    CHECK(trackToJson(rig.track("Voice")) == original);
    CHECK(rig.song().media.size() == 2);
    REQUIRE(doc.redo());
    const juce::TemporaryFile file(".bitlody");
    REQUIRE(rig.session.saveSong(file.getFile()));
    REQUIRE(rig.session.openSong(file.getFile()));
    REQUIRE(rig.song().media.size() == 3);
    const auto reopened = rig.session.engine().media().load(rig.song().media.back());
    REQUIRE(reopened);
    CHECK(reopened->channels == audio->channels);
}

TEST_CASE("audio join can keep the cut, leave duration unchanged or reject invalid input") {
    Takes rig;
    SECTION("retain two editable clips at the middle of an overlap") {
        rig.ok("audio_join", {{"clip", rig.clips()}, {"crossfade_ms", 50}, {"keep_cut", true}});
        const auto& left = rig.clip(rig.a.str());
        const auto& right = rig.clip(rig.b.str());
        CHECK(left.audio.media == right.audio.media);
        CHECK(left.end() == right.start);
        CHECK(right.start == beatsToTicks(1.95));
        CHECK(right.audio.offsetSeconds == Catch::Approx(0.475));
    }
    SECTION("no overlap") {
        rig.ok("audio_join", {{"clip", rig.clips()}, {"crossfade_ms", 0}});
        CHECK(rig.clip(rig.a.str()).length == 2 * kTicksPerBeat);
    }
    SECTION("cross-track join") {
        rig.ok("track_add", {{"name", "Second"}, {"type", "audio"}});
        rig.ok("clip_move", {{"clip", rig.b.str()}, {"track", "Second"}});
        CHECK(rig.fails("audio_join", {{"clip", rig.clips()}}).code == "not_possible");
    }
    SECTION("protected audio") {
        REQUIRE(rig.session.document().edit({"Lock"}, [](Project& p) -> Result<void> { p.tracks.front().edit().locked = true; return {}; }));
        CHECK(rig.fails("audio_join", {{"clip", rig.clips()}}).code == "locked");
    }
    SECTION("a concurrent edit wins") {
        std::optional<CommandResult> result;
        auto& doc = rig.session.document();
        CommandContext context{rig.session, doc, Actor::user()};
        rig.session.commands().execute(context, "audio_join", {{"clip", rig.clips()}}, [&](CommandResult r) { result = std::move(r); });
        REQUIRE_FALSE(result);
        rig.ok("clip_set", {{"clip", rig.a.str()}, {"name", "Changed"}});
        for (int i = 0; i < 1000 && !result; ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil(10);
        REQUIRE(result);
        REQUIRE_FALSE(*result);
        CHECK(result->error().code == "conflict");
        CHECK(rig.clip(rig.a.str()).name == "Changed");
        CHECK(rig.song().media.size() == 2);
    }
}

TEST_CASE("audio loops and retiming are editable, serializable and validated") {
    Takes rig;
    const auto steps = rig.steps();
    const auto id = rig.b.str();
    rig.ok("clip_loop", {{"clip", id}, {"length", 1}, {"end", "3:1"}});
    CHECK(rig.clip(id).loopLength == kTicksPerBeat);
    CHECK(rig.clip(id).length == 6 * kTicksPerBeat);
    const Json points = Json::array({{{"source", 0.25}, {"at", 0.5}}});
    rig.ok("clip_warp", {{"clip", id}, {"anchors", points}});
    REQUIRE(rig.steps() == steps + 2);
    CHECK(rig.clip(id).audio.warp == std::vector<AudioAnchor>{{480, 240}, {960, 960}});
    const auto state = rig.ok("song_read", {{"include", Json::array({"clips"})}});
    const auto& info = state.at("tracks").front().at("clips").back();
    CHECK(info.at("anchors") == points);
    CHECK(info.at("loop_length") == 1.0);
    rig.fails("clip_warp", {{"clip", id}, {"anchors", Json::array({{{"source", 1.25}, {"at", 0.5}}})}});
    rig.fails("clip_warp", {{"clip", id}, {"anchors", Json::array({{{"source", 0.5}, {"at", 0.25}}, {{"source", 0.3}, {"at", 0.5}}})}});
    REQUIRE(rig.session.document().undo());
    CHECK(rig.clip(id).audio.warp.empty());
    REQUIRE(rig.session.document().redo());
    const Json before = trackToJson(rig.track("Voice"));
    const juce::TemporaryFile file(".bitlody");
    REQUIRE(rig.session.saveSong(file.getFile()));
    REQUIRE(rig.session.openSong(file.getFile()));
    CHECK(trackToJson(rig.track("Voice")) == before);
    rig.ok("clip_warp", {{"clip", id}, {"anchors", Json::array()}});
    CHECK(rig.clip(id).audio.warp.empty());
}
