// The browser as somebody uses it: with the mouse, the keyboard and other programs that change things meanwhile.
#include "Rig.h"

#include "core/Edit.h"

#include <algorithm>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

const std::string kSquareOne = preset("chip", "Square One"), kPulseHero = preset("chip", "Pulse Hero"), kTriangle = preset("chip", "Triangle Bass");

TrackId addTrack(Rig& r, const char* type, const char* name) {
    const auto answer = r.session->run("track_add", {{"type", type}, {"name", name}});
    REQUIRE(answer);
    return *TrackId::parse(answer->data.at("track").get<std::string>());
}
void select(Rig& r, TrackId track) {
    r.ui.editor().track = track;
    r.ui.editor().tracks.clear();
    r.ui.editor().notify();
}

}  // namespace

TEST_CASE("a new user sees sounds at once, and folders open with a click") {
    Rig r;
    auto& tree = r.tree("instruments");
    CHECK(tree.isOpen("device:chip"));
    CHECK(tree.rowOf(kSquareOne) >= 0);
    CHECK(tree.rowOf("device:fm") > tree.rowOf(kSquareOne));

    r.click(tree, "device:chip");
    CHECK_FALSE(tree.isOpen("device:chip"));
    CHECK(tree.rowOf(kSquareOne) < 0);
    r.click(tree, "device:poly");
    CHECK(tree.isOpen("device:poly"));
}

TEST_CASE("every tab has something to show, and the last one comes back") {
    Rig r;
    addTrack(r, "instrument", "Lead");
    for (const auto& [index, shown] : std::vector<std::pair<int, const char*>>{{0, "browser.instruments"}, {1, "browser.effects"}, {2, "browser.presets"}, {3, "browser.first_folder"}, {4, "browser.first_scan"}}) {
        r.openTab(index);
        INFO(index);
        CHECK(r.isShown(shown));
    }
    r.openTab(1);
    CHECK(r.tree("effects").isOpen("group:fx:Dynamics"));
    r.openTab(2);
    CHECK(r.tree("presets").rowOf("group:sounds:Lead") >= 0);

    r.click(r.tree("presets"), "group:sounds:Bass");
    r.panel.reset();
    r.makePanel();
    CHECK(r.tree("presets").isOpen("group:sounds:Bass"));
}

TEST_CASE("tabs keep their place") {
    Rig r;
    auto& tree = r.tree("instruments");
    r.click(tree, kTriangle);
    const int row = tree.current();
    r.openTab(1);
    CHECK_FALSE(r.isShown("browser.instruments"));
    r.openTab(0);
    CHECK(tree.current() == row);
    CHECK(tree.selectedKeys() == std::vector<std::string>{kTriangle});
}

TEST_CASE("drums from all devices are in one group") {
    Rig r;
    r.openTab(2);
    auto& tree = r.tree("presets");
    CHECK(tree.rowOf("group:sounds:Drums") >= 0);
    CHECK(tree.rowOf("group:sounds:Kit") < 0);
    r.click(tree, "group:sounds:Drums");
    CHECK(tree.rowOf(preset("drums", "808")) >= 0);
}

// ------------------------------------------------------------------------------------- into the song
TEST_CASE("a double click plays a sound on the selected track, or makes a new one") {
    Rig r;
    auto& tree = r.tree("instruments");
    r.click(tree, kPulseHero, 2);
    REQUIRE(r.ui.project().tracks.size() == 1);
    const TrackId made = r.ui.project().tracks.front()->id;
    CHECK(r.ui.project().tracks.front()->devices.front()->type == "chip");
    CHECK(r.ui.editor().track == made);

    r.click(tree, kTriangle, 2);
    CHECK(r.ui.project().tracks.size() == 1);
    REQUIRE(r.ui.project().tracks.front()->devices.size() == 1);
    CHECK(r.ui.project().tracks.front()->devices.front()->name == "Triangle Bass");
    REQUIRE(r.doc().undo());
    CHECK(r.ui.project().tracks.front()->devices.front()->name == "Pulse Hero");

    // Now it is in the list of what was used last.
    r.openTab(6);
    auto& stars = r.tree("favourites");
    CHECK(stars.rowOf("group:recent") >= 0);
    CHECK(stars.rowOf(browser::placed("recent", kTriangle)) >= 0);
}

TEST_CASE("effects go to the end of the chain, and without a track there is help") {
    Rig r;
    r.openTab(1);
    auto& tree = r.tree("effects");
    r.click(tree, "device:reverb", 2);
    CHECK(r.ui.project().tracks.empty());

    const TrackId track = addTrack(r, "instrument", "Lead");
    select(r, track);
    const auto before = r.ui.project().findTrack(track)->devices.size();
    r.click(tree, "device:reverb", 2);
    REQUIRE(r.ui.project().findTrack(track)->devices.size() == before + 1);
    CHECK(r.ui.project().findTrack(track)->devices.back()->type == "reverb");
}

TEST_CASE("the keyboard goes everywhere") {
    Rig r;
    auto& tree = r.tree("instruments");
    r.click(tree, kSquareOne);
    CHECK(tree.hasFocus());
    r.press(juce::KeyPress::downKey);
    CHECK(tree.selectedKeys() == std::vector<std::string>{kPulseHero});
    r.press(juce::KeyPress::leftKey);
    CHECK(tree.selectedKeys() == std::vector<std::string>{"device:chip"});
    r.press(juce::KeyPress::leftKey);
    CHECK_FALSE(tree.isOpen("device:chip"));
    r.press(juce::KeyPress::rightKey);
    CHECK(tree.isOpen("device:chip"));
    r.press(juce::KeyPress::downKey);
    CHECK(tree.selectedKeys() == std::vector<std::string>{kSquareOne});
    r.press(juce::KeyPress::returnKey);
    CHECK(r.ui.project().tracks.size() == 1);
    r.press(juce::KeyPress::escapeKey);         // stops what plays
    r.press(juce::KeyPress::escapeKey);         // leaves
    CHECK_FALSE(tree.hasFocus());
}

TEST_CASE("keys that belong to the song do nothing to it from here") {
    Rig r;
    const TrackId track = addTrack(r, "instrument", "Lead");
    select(r, track);
    auto& tree = r.tree("instruments");
    r.click(tree, kSquareOne);
    const auto revision = r.doc().revision();
    for (const char* action : {"edit.delete", "edit.rename", "edit.select_all", "edit.select_none"}) CHECK(r.act(action));
    CHECK(r.doc().revision() == revision);
    CHECK(tree.selectedKeys().empty());
    // Without the keyboard in the list they are for whoever comes next.
    tree.leaveFocus();
    CHECK_FALSE(r.act("edit.delete"));
}

// ----------------------------------------------------------------------------------------- searching
TEST_CASE("typing finds sounds in both languages, and Return takes the first one") {
    Rig r;
    r.type("pulse hero");
    auto& results = r.tree("results");
    REQUIRE(results.selectedKeys() == std::vector<std::string>{kPulseHero});
    CHECK(r.view("browser.search").hasFocus());
    r.press(juce::KeyPress::returnKey);
    REQUIRE(r.ui.project().tracks.size() == 1);
    CHECK(r.ui.project().tracks.front()->devices.front()->name == "Pulse Hero");

    r.press(juce::KeyPress::escapeKey);
    CHECK_FALSE(r.isShown("browser.results"));
    CHECK(r.isShown("browser.instruments"));

    // The Chinese name, its pinyin, and what kind of thing it is.
    for (const char* typed : {"脉冲英雄", "mcyx", "maichong yingxiong"}) {
        r.act("view.search_browser");
        r.input.type(typed);
        r.run(3);
        INFO(typed);
        CHECK(r.tree("results").rowOf(kPulseHero) >= 0);
        CHECK(r.text(r.tree("results"), kPulseHero) == "Pulse Hero");
    }
    r.act("view.search_browser");
    r.input.type("dynamics");
    r.run(3);
    CHECK(r.tree("results").rowOf("device:compressor") >= 0);
}

TEST_CASE("two letters do not find half of everything") {
    Rig r;
    r.type("mc");
    auto& results = r.tree("results");
    CHECK(results.rowOf(kPulseHero) >= 0);                  // 脉冲
    CHECK(results.rowOf(preset("drums", "808")) < 0);       // "drum maCHine"
    CHECK(results.rowCount() < 40);
}

TEST_CASE("from the search into the results and back") {
    Rig r;
    r.type("bass");
    auto& results = r.tree("results");
    r.press(juce::KeyPress::downKey);
    CHECK(results.hasFocus());
    const auto first = results.selectedKeys();
    r.press(juce::KeyPress::downKey);
    CHECK(results.selectedKeys() != first);
    r.press(juce::KeyPress::upKey);
    r.press(juce::KeyPress::upKey);
    CHECK(r.view("browser.search").hasFocus());

    r.input.type("zzqqxx");
    r.run(3);
    REQUIRE(r.waitUntil([&] { return !r.isShown("browser.results"); }));
    r.openTab(1);                                           // a tab ends the search
    CHECK(dynamic_cast<SearchField&>(r.view("browser.search")).text().empty());
    CHECK(r.isShown("browser.effects"));
}

// ----------------------------------------------------------------------------------------- listening
TEST_CASE("selecting plays a phrase and leaves the song alone") {
    Rig r;
    addTrack(r, "instrument", "Lead");
    const auto revision = r.doc().revision();
    auto& tree = r.tree("instruments");
    r.click(tree, kSquareOne);
    REQUIRE(tree.isSounding(kSquareOne));
    CHECK(r.waitUntil([&] { return r.ui.engine().isPreviewing(); }));
    CHECK(r.doc().revision() == revision);

    r.click(tree, kSquareOne);                              // the same again: stop
    CHECK_FALSE(tree.isSounding(kSquareOne));
    CHECK_FALSE(r.ui.engine().isPreviewing());
    r.click(tree, kSquareOne);                              // and play once more, without waiting
    CHECK(r.waitUntil([&] { return r.ui.engine().isPreviewing(); }));

    // It ends by itself.
    std::vector<float> left(2048), right(2048);
    for (int i = 0; i < 600 && r.ui.engine().isPreviewing(); ++i) r.ui.engine().pump(2048, left.data(), right.data());
    CHECK_FALSE(r.ui.engine().isPreviewing());
    CHECK(r.waitUntil([&] { return !tree.isSounding(kSquareOne); }));
}

TEST_CASE("listening can be left to the button") {
    Rig r;
    auto& tree = r.tree("instruments");
    const auto button = r.view("browser.auto").areaIn(r.root);
    r.input.click(button.cx(), button.cy());
    CHECK_FALSE(r.session->settings().get("library.audition", true));
    r.click(tree, kSquareOne);
    CHECK_FALSE(tree.isSounding(kSquareOne));
    const auto play = r.view("browser.play").areaIn(r.root);
    r.input.click(play.cx(), play.cy());
    r.run(3);
    CHECK(tree.isSounding(kSquareOne));
    // The next one is only looked at.
    r.press(juce::KeyPress::downKey);
    CHECK_FALSE(tree.isSounding(kPulseHero));
}

// ------------------------------------------------------------------------------------ favourites
TEST_CASE("stars collect what is needed often") {
    Rig r;
    auto& tree = r.tree("instruments");
    const auto p = r.at(tree, kPulseHero);
    const float star = tree.areaIn(r.root).x + tree.rowArea(tree.rowOf(kPulseHero)).right() - 12.0f;
    r.input.click(star, p.y);
    r.run(3);
    CHECK(r.session->settings().get("library.favourites", Json::array()) == Json::array({kPulseHero}));

    r.openTab(6);
    auto& stars = r.tree("favourites");
    REQUIRE(stars.rowOf(kPulseHero) >= 0);
    r.click(stars, kPulseHero);
    CHECK(r.act("edit.delete"));
    r.run(20);
    CHECK(r.session->settings().get("library.favourites", Json::array()).empty());
}

TEST_CASE("presets of the user appear, and can be deleted after a question") {
    Rig r;
    const TrackId track = addTrack(r, "instrument", "Lead");
    REQUIRE(r.session->run("device_add", {{"track", track.str()}, {"device", "chip"}, {"preset", "Pulse Hero"}}));
    const auto device = r.ui.project().findTrack(track)->devices.front()->id.str();
    REQUIRE(r.session->run("preset_save", {{"device", device}, {"name", "我的主音"}, {"category", "Lead"}}));
    r.openTab(2);
    auto& tree = r.tree("presets");
    REQUIRE(r.waitUntil([&] { return tree.rowOf("group:mine") >= 0; }));
    tree.setOpen("group:mine", true, false);
    const auto key = preset("chip", "我的主音");
    REQUIRE(tree.rowOf(key) >= 0);
    r.click(tree, key);
    CHECK(r.act("edit.delete"));
    REQUIRE(r.ui.overlay->isModal());
    r.press(juce::KeyPress::escapeKey);
    r.run(20);
    CHECK(tree.rowOf(key) >= 0);
}

// ----------------------------------------------------------------------------------------- the song
TEST_CASE("the song tab lists audio and clips, and cleans up") {
    Rig r;
    TempFolder sounds;
    writeTone(sounds.at("used.wav"), 1.0);
    writeTone(sounds.at("spare.wav"), 0.5);
    const TrackId audio = addTrack(r, "audio", "Vocals");
    const TrackId keys = addTrack(r, "instrument", "Keys");
    for (const auto& [name, at] : std::vector<std::pair<const char*, const char*>>{{"used.wav", "1"}, {"spare.wav", "5"}})
        REQUIRE(r.session->run("clip_add", {{"track", audio.str()}, {"at", at}, {"file", fromJuce(sounds.at(name).getFullPathName())}}));
    REQUIRE(r.ui.project().media.size() == 2);
    REQUIRE(r.session->run("clip_remove", {{"clip", r.ui.project().findTrack(audio)->clips.back()->id.str()}}));
    REQUIRE(r.session->run("clip_add", {{"track", keys.str()}, {"at", "5"}, {"length", "4 bars"}, {"name", "Chords"}}));

    r.openTab(5);
    auto& tree = r.tree("song");
    const auto media = [&](std::size_t i) { return "media:" + r.ui.project().media[i].id.str(); };
    CHECK(tree.rowOf("group:media") >= 0);
    CHECK(tree.rowOf(media(0)) >= 0);
    REQUIRE(tree.rowOf("group:unused") >= 0);
    tree.setOpen("group:unused", true, false);
    CHECK(tree.rowOf(media(1)) >= 0);

    // A double click on a clip shows it in the arrangement.
    const std::string folder = "group:track:" + keys.str(), clip = "clip:" + r.ui.project().findTrack(keys)->clips.front()->id.str();
    tree.setOpen(folder, true, false);
    REQUIRE(tree.rowOf(clip) >= 0);
    CHECK(r.text(tree, clip) == "Chords");
    ClipId shown;
    r.session->ui.reveal = [&](TrackId, ClipId c, DeviceId) { shown = c; };
    r.click(tree, clip, 2);
    CHECK(shown.str() == clip.substr(5));
    CHECK(r.ui.editor().clip == shown);

    // Changes from anywhere arrive.
    REQUIRE(r.session->run("clip_set", {{"clip", shown.str()}, {"name", "Verse"}}));
    r.run(20);
    CHECK(r.text(tree, clip) == "Verse");

    const auto button = r.view("browser.remove_unused").areaIn(r.root);
    r.input.click(button.cx(), button.cy());
    r.run(20);
    CHECK(r.ui.project().media.size() == 1);
    CHECK(tree.rowOf("group:unused") < 0);
    REQUIRE(r.doc().undo());
    r.run(20);
    CHECK(r.ui.project().media.size() == 2);
}

TEST_CASE("what is deleted while it is selected or dragged does no harm") {
    Rig r;
    const TrackId keys = addTrack(r, "instrument", "Keys");
    REQUIRE(r.session->run("clip_add", {{"track", keys.str()}, {"at", "1"}, {"length", "4 bars"}}));
    r.openTab(5);
    auto& tree = r.tree("song");
    const std::string folder = "group:track:" + keys.str(), clip = "clip:" + r.ui.project().findTrack(keys)->clips.front()->id.str();
    tree.setOpen(folder, true, false);
    r.click(tree, clip);
    REQUIRE(r.session->run("track_remove", {{"track", keys.str()}}));
    r.run(20);
    const auto play = r.view("browser.play").areaIn(r.root);
    r.input.click(play.cx(), play.cy());
    r.run(20);
    CHECK_FALSE(r.isShown("browser.song"));             // the song is empty again

    r.openTab(0);
    auto& sounds = r.tree("instruments");
    const auto from = r.at(sounds, kSquareOne);
    r.input.press(from.x, from.y);
    r.input.drag(from.x + 30.0f, from.y);
    r.doc().load(Project::createEmpty());
    r.input.drag(400.0f, 200.0f);
    r.input.release(400.0f, 200.0f);
    r.run(20);
    CHECK(r.ui.project().tracks.empty());
}

// ------------------------------------------------------------------------------------------ dragging
TEST_CASE("everything can be dragged to other panels") {
    Rig r;
    Catcher other(r.ui);
    r.root.addAndMakeVisible(other);
    other.setBounds(260, 0, 340, 640);
    r.overlay->attach();
    r.overlay->resize();
    const auto drag = [&](BrowserTree& tree, const std::string& key) {
        const auto from = r.at(tree, key);
        r.input.press(from.x, from.y);
        for (int i = 1; i <= 10; ++i) {
            r.input.drag(from.x + 30.0f * static_cast<float>(i), from.y);
            r.frame();
        }
        r.input.release(from.x + 300.0f, from.y);
        r.run(5);
    };
    drag(r.tree("instruments"), kPulseHero);
    REQUIRE(other.got.size() == 1);
    CHECK(other.got.back().kind == "device");
    CHECK(other.got.back().data.value("preset", "") == "Pulse Hero");
    // Nothing came of it, so it was not used.
    CHECK(r.session->settings().get("library.recent", Json::array()).empty());

    other.then = [&] { REQUIRE(r.session->run("track_add", {{"type", "instrument"}, {"sound", "Pulse Hero"}})); };
    drag(r.tree("instruments"), kPulseHero);
    CHECK(r.session->settings().get("library.recent", Json::array()) == Json::array({kPulseHero}));

    r.openTab(1);
    drag(r.tree("effects"), "device:delay");
    CHECK(other.got.back().kind == "device");
    other.then = {};
    r.root.removeChildComponent(&other);
}

// -------------------------------------------------------------------------------------------- plug-ins
TEST_CASE("plug-ins are sorted by what they do, and failures say why") {
    Rig r(true);
    r.openTab(4);
    auto& tree = r.tree("plugins");
    REQUIRE(tree.rowOf("group:instruments") >= 0);
    CHECK(tree.isOpen("group:instruments"));
    CHECK_FALSE(tree.isOpen("group:failed"));
    tree.setOpen("group:failed", true, false);
    const int row = tree.rowOf("failed:Broken Reverb.vst3 crashed while it was loaded");
    REQUIRE(row >= 0);
    CHECK(tree.itemAt(row).row.text == "Broken Reverb.vst3");
    CHECK(tree.hintOf(row).find("crashed while it was loaded") != std::string::npos);

    // A star is shared with everybody else who asks the plug-in catalog.
    const auto installed = r.ui.engine().plugins().plugins();
    const auto dexed = std::find_if(installed.begin(), installed.end(), [](const PluginInfo& p) { return p.ref.name == "Dexed"; });
    REQUIRE(dexed != installed.end());
    const std::string id = dexed->ref.identifier, key = "plugin:" + id;
    const auto p = r.at(tree, key);
    r.input.click(tree.areaIn(r.root).x + tree.rowArea(tree.rowOf(key)).right() - 12.0f, p.y);
    r.run(20);
    CHECK(r.ui.engine().plugins().find(id)->favourite);
    CHECK(tree.rowOf("group:favourites") >= 0);
    r.openTab(6);
    CHECK(r.tree("favourites").rowOf(key) >= 0);

    r.type("dexed");
    CHECK(r.tree("results").selectedKeys() == std::vector<std::string>{key});
}

TEST_CASE("a scan shows how far it is") {
    Rig r;
    TempFolder folder;
    for (int i = 0; i < 3; ++i) REQUIRE(folder.at("Fake " + std::to_string(i) + ".vst3").replaceWithText("not a plug-in"));
    auto& host = r.ui.engine().plugins();
    host.setScanOptions({2000, 1, false, {"VST3"}});                // only what is in this folder
    host.addSearchFolder(folder.file);
    r.openTab(4);
    CHECK(r.isShown("browser.first_scan"));
    host.scan();
    CHECK(host.scanStatus().running);
    r.run(20);
    CHECK(r.isShown("browser.stop_scan"));                          // nothing was dispatched meanwhile, so it still runs
    CHECK_FALSE(r.isShown("browser.scan"));
    REQUIRE(r.waitUntil([&] { return !host.scanStatus().running; }));
    r.run(20);
    auto& tree = r.tree("plugins");
    CHECK(tree.rowOf("group:failed") >= 0);
    CHECK_FALSE(tree.isOpen("group:failed"));
    CHECK(r.isShown("browser.scan"));
    CHECK_FALSE(r.isShown("browser.stop_scan"));
}

// ------------------------------------------------------------------------------------------- the rest
TEST_CASE("menus offer what fits the thing under the pointer") {
    Rig r;
    auto& tree = r.tree("instruments");
    const auto p = r.at(tree, kPulseHero);
    r.input.click(p.x, p.y, juce::ModifierKeys::rightButtonModifier);
    r.run(5);
    CHECK(r.ui.overlay->isOpenFor(tree));
    CHECK_FALSE(tree.isSounding(kPulseHero));               // a right click is not a wish to hear it
    r.press(juce::KeyPress::escapeKey);
    r.run(20);
    CHECK_FALSE(r.ui.overlay->isOpenFor(tree));
    CHECK(r.act("menu.context"));
    CHECK(r.ui.overlay->isOpenFor(tree));
}

TEST_CASE("the language changes everything at once") {
    Rig r;
    auto& tree = r.tree("instruments");
    CHECK(r.text(tree, kPulseHero) == "Pulse Hero");
    r.ui.chinese = true;
    r.run(3);
    CHECK(r.text(tree, kPulseHero) == "脉冲英雄");
    r.type("hero");                                         // and the English names are still found
    CHECK(r.tree("results").rowOf(kPulseHero) >= 0);
}

TEST_CASE("every size works") {
    Rig r;
    r.click(r.tree("instruments"), kSquareOne);
    for (const auto& [w, h] : std::vector<std::pair<int, int>>{{232, 640}, {120, 400}, {600, 1400}, {232, 250}, {232, 120}, {60, 40}, {1, 1}, {232, 640}}) {
        r.panel->setSize(w, h);
        r.run(3);
        for (int tab = 0; tab < 7 && w >= 120 && h >= 120; ++tab) {
            const auto tabs = r.view("browser.tabs").areaIn(r.root);
            r.input.click(tabs.x + tabs.w * (static_cast<float>(tab) + 0.5f) / 7.0f, tabs.cy());
            r.run(2);
        }
    }
    CHECK(r.isShown("browser.preview"));
}
