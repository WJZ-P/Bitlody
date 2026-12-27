#include "Support.h"
#include "api/Recovery.h"
#include "engine/media/WorkingFolders.h"
#include "core/ProjectJson.h"

#include <string>

using namespace bitlody;
using namespace bitlody::test;

TEST_CASE("recovery keeps five completed revisions and can skip a damaged latest point", "[songs]") {
    TempFolder temp;
    AppOptions options;
    options.settingsDir = temp.folder;
    options.server = false;
    App app(options);
    const auto song = temp.folder.getChildFile("Original.bitlody");
    REQUIRE(song.replaceWithText("original"));
    for (int i = 1; i <= 7; ++i) {
        auto p = Project::createEmpty();
        p.name = "Take " + std::to_string(i);
        REQUIRE(recovery::write(temp.folder, "autosave-test", i, p, song, {}));
    }
    const auto list = app.user("song_recovery");
    REQUIRE(list);
    REQUIRE(list->data.at("copies").size() == 5);
    const auto copies = recovery::points(temp.folder);
    REQUIRE(copies.size() == 5);
    REQUIRE(copies.front().replaceWithText("{"));
    CHECK_FALSE(app.ai("song_recover", {{"id", copies.front().getFileName().toStdString()}}));
    CHECK_FALSE(app.ai("song_recover", {{"id", "../Original.bitlody"}}));
    REQUIRE(app.ai("song_recover", {{"id", "autosave-test.4.bitlody"}}));
    CHECK(app.song().project().name == "Take 4");
    CHECK(app.song().project().bypassPlugins);
    CHECK(app.song().isModified());
    CHECK(app.session().songFile() == juce::File());
    CHECK_FALSE(app.user("song_save"));
    CHECK(app.ai("song_recover", {{"id", "autosave-test.3.bitlody"}}).error().code == "unsaved_changes");
    CHECK(song.loadFileAsString() == "original");
    recovery::clear(temp.folder, "autosave-test");
    CHECK(recovery::points(temp.folder).empty());
}

TEST_CASE("opening a safe copy preserves external plug-in settings and needs a fresh file", "[songs]") {
    TempFolder temp;
    App app;
    Project p = Project::createEmpty();
    Track t;
    t.id = p.makeId<TrackId>();
    Device d;
    d.type = "plugin";
    d.id = p.makeId<DeviceId>();
    d.plugin.format = "VST3";
    d.plugin.identifier = "not installed";
    d.pluginState.edit() = "AAAB";
    t.devices.emplace_back(d);
    p.tracks.emplace_back(t);
    const auto file = temp.folder.getChildFile("Repair.bitlody");
    REQUIRE(file.replaceWithText(juce::String::fromUTF8(projectToJson(p).dump().c_str())));
    const auto opened = app.user("song_open", {{"path", file.getFullPathName().toStdString()}, {"bypass_plugins", true}});
    REQUIRE(opened);
    CHECK(app.session().songFile() == juce::File());
    CHECK(app.session().engine().plugin(d.id) == nullptr);
    REQUIRE(app.song().project().findDevice(d.id));
    CHECK(*app.song().project().findDevice(d.id)->pluginState == *d.pluginState);
    CHECK(app.session().engine().deviceStatus(d.id).message.find("bypassed") != std::string::npos);
    CHECK_FALSE(app.user("song_save"));
    const auto round = projectFromJson(projectToJson(app.song().project()));
    REQUIRE(round);
    CHECK_FALSE(round->bypassPlugins);
    CHECK(round->findDevice(d.id)->enabled);
}

TEST_CASE("live recovery points are hidden and a crash folder survives the two-week sweep", "[songs]") {
    TempFolder temp;
    AppOptions options;
    options.settingsDir = temp.folder;
    options.server = false;
    App app(options);
    const auto media = temp.folder.getChildFile("Unsaved").getChildFile("Song-old");
    REQUIRE(media.createDirectory());
    REQUIRE(media.getChildFile("take.wav").replaceWithText("untouched"));
    const auto orphan = media.getSiblingFile("Song-orphan");
    REQUIRE(orphan.createDirectory());
    const auto active = media.getSiblingFile("Song-active");
    REQUIRE(active.createDirectory());
    Project p = Project::createEmpty();
    Media m;
    m.id = p.makeId<MediaId>();
    m.file = "take.wav";
    p.media.push_back(m);
    REQUIRE(recovery::write(temp.folder, "autosave-old", 1, p, {}, media));
    recovery::markActive("autosave-old", true);
    CHECK(recovery::points(temp.folder).empty());
    recovery::markActive("autosave-old", false);
    CHECK(recovery::references(temp.folder, media));
    // Advance the sweep clock for both folders. The orphan is a control that proves
    // the expiry branch ran, regardless of platform folder timestamp support.
    const auto future = juce::Time::getCurrentTime() + juce::RelativeTime::days(25);
    auto& pool = app.session().engine().media();
    const auto marker = active.getChildFile(engine::kLastUse);
    REQUIRE(marker.create());
    REQUIRE(marker.setLastModificationTime(future - juce::RelativeTime::days(1)));
    engine::sweepWorkingFolders(media.getParentDirectory(), pool.folder(), future, pool.neededForRecovery);
    CHECK_FALSE(orphan.exists());
    CHECK(active.isDirectory());
    REQUIRE(media.getChildFile("take.wav").existsAsFile());
    REQUIRE(app.ai("song_recover", {{"id", "autosave-old.1.bitlody"}}));
    CHECK(media.getChildFile("take.wav").loadFileAsString() == "untouched");
    CHECK(app.session().engine().media().fileOf(m) != media.getChildFile("take.wav"));
    CHECK(app.session().engine().media().fileOf(m).loadFileAsString() == "untouched");
}
