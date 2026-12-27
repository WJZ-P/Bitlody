#include "Rig.h"
#include "core/Edit.h"
#include "core/ProjectJson.h"
#include "engine/Freeze.h"

#include <string>

using namespace bitlody;
using namespace bitlody::testing;

TEST_CASE("freeze replaces live instruments with audio and preserves editable source across save and undo") {
    Rig r;
    r.ok("track_add", {{"name", "Keys"}, {"sound", "poly"}});
    r.ok("notes_write", {{"track", "Keys"}, {"text", "keys/4: C4 E4 - -"}});
    r.ok("automation_points", Json::parse(R"({"track":"Keys","param":"cutoff","points":[{"at":"1","value":"300Hz"},{"at":"2","value":"6kHz"}]})"));
    const auto original = trackToJson(r.track("Keys"));
    const auto steps = r.steps();
    auto& doc = r.session.document();
    r.ok("track_freeze", {{"track", "Keys"}});
    REQUIRE(r.steps() == steps + 1);
    const auto media = r.track("Keys").frozenMedia;
    REQUIRE(media);
    const auto* audio = r.song().findMedia(media);
    REQUIRE(audio);
    CHECK(r.session.engine().media().fileOf(*audio).existsAsFile());
    const auto playing = engine::playbackProject(doc.snapshot());
    const auto& track = *playing->tracks.front();
    CHECK(track.type == TrackType::audio);
    REQUIRE(track.clips.size() == 1);
    CHECK(track.clips.front()->audio.media == media);
    CHECK(track.devices.empty());
    CHECK(track.automation.empty());
    CHECK_FALSE(track.mute);
    REQUIRE(doc.undo());
    CHECK(trackToJson(r.track("Keys")) == original);
    REQUIRE(doc.redo());
    r.fails("track_freeze", {{"track", "Keys"}});
    SECTION("save, reopen and unfreeze") {
        const juce::TemporaryFile file(".bitlody");
        REQUIRE(r.session.saveSong(file.getFile()));
        REQUIRE(r.session.openSong(file.getFile()));
        CHECK(r.track("Keys").frozenMedia == media);
        r.ok("track_unfreeze", {{"track", "Keys"}});
        CHECK(trackToJson(r.track("Keys")) == original);
        CHECK_FALSE(r.song().findMedia(media));
        REQUIRE(doc.undo());
        CHECK(r.track("Keys").frozenMedia == media);
        REQUIRE(r.song().findMedia(media));
        CHECK(r.session.engine().media().fileOf(*r.song().findMedia(media)).existsAsFile());
        REQUIRE(doc.redo());
        REQUIRE(r.session.saveSong(file.getFile()));
        REQUIRE(r.session.openSong(file.getFile()));
        CHECK_FALSE(r.song().findMedia(media));
    }
    SECTION("mixing stays live, changing the source brings the instrument back") {
        REQUIRE(doc.edit({"Adjust level"}, [](Project& p) -> Result<void> { p.tracks[0].edit().volumeDb = -7.0; return {}; }));
        CHECK(r.track("Keys").frozenMedia == media);
        r.ok("notes_transpose", {{"track", "Keys"}, {"semitones", 2}});
        CHECK_FALSE(r.track("Keys").frozenMedia);
        CHECK_FALSE(r.song().findMedia(media));
        REQUIRE(doc.undo());
        CHECK(r.track("Keys").frozenMedia == media);
        REQUIRE(r.song().findMedia(media));
        REQUIRE(doc.redo());
        r.ok("track_freeze", {{"track", "Keys"}});
        CHECK(r.song().media.size() == 1);
        CHECK(r.track("Keys").frozenMedia != media);
    }
    SECTION("a duplicate keeps its frozen recording until the last track releases it") {
        const auto copy = r.ok("track_duplicate", {{"track", "Keys"}}).at("track").get<std::string>();
        REQUIRE(r.track(copy).frozenMedia == media);
        r.ok("track_unfreeze", {{"track", "Keys"}});
        REQUIRE(r.song().findMedia(media));
        r.ok("track_unfreeze", {{"track", copy}});
        CHECK_FALSE(r.song().findMedia(media));
        REQUIRE(doc.undo());
        REQUIRE(r.song().findMedia(media));
        CHECK(r.track(copy).frozenMedia == media);
    }
    SECTION("a recording reused on an audio track stays in the song") {
        REQUIRE(doc.edit({"Reuse"}, [media](Project& p) -> Result<void> {
            edit::NewTrack t;
            t.type = TrackType::audio;
            const auto id = edit::addTrack(p, t);
            if (!id) return id.error();
            edit::NewAudioClip clip;
            clip.media = media;
            const auto made = edit::addAudioClip(p, *id, clip);
            if (!made) return made.error();
            return {};
        }));
        r.ok("track_unfreeze", {{"track", "Keys"}});
        CHECK(r.song().findMedia(media));
    }
    SECTION("a sample in a nested device state keeps the render alive") {
        r.ok("track_add", {{"name", "Kit"}, {"sound", "drums"}});
        const auto kit = r.track("Kit").id;
        REQUIRE(doc.edit({"Reuse sample"}, [kit, media](Project& p) -> Result<void> {
            p.editTrack(kit)->devices.front().edit().state.edit()["pads"]["kick"]["sample"] = media.str();
            return {};
        }));
        r.ok("track_unfreeze", {{"track", "Keys"}});
        CHECK(r.song().findMedia(media));
    }
}

TEST_CASE("locating missing audio keeps the media id and undo restores the old location") {
    Rig r;
    const juce::TemporaryFile good(".wav"), wrong(".wav");
    REQUIRE(writeAudioFile(AudioData::silence(1, 2048, 48000), good.getFile(), "wav16"));
    REQUIRE(writeAudioFile(AudioData::silence(1, 512, 48000), wrong.getFile(), "wav16"));
    r.ok("media_import", {{"file", good.getFile().getFullPathName().toStdString()}});
    const auto original = r.song().media.front();
    REQUIRE(r.session.engine().media().fileOf(original).deleteFile());
    CHECK(r.ok("media_missing").at("missing").size() == 1);
    r.fails("media_relink", {{"media", original.id.str()}, {"file", wrong.getFile().getFullPathName().toStdString()}});
    r.ok("media_relink", {{"media", original.id.str()}, {"file", good.getFile().getFullPathName().toStdString()}});
    CHECK(r.ok("media_missing").at("missing").empty());
    CHECK(r.song().media.front().id == original.id);
    CHECK(r.song().media.front().file != original.file);
    REQUIRE(r.session.document().undo());
    CHECK(r.ok("media_missing").at("missing").size() == 1);
}
