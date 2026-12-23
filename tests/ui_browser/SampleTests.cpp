// Sample folders on a real disk: reading, watching, searching, and what is put into the song.
#include "Rig.h"

#include "ui/browser/FolderDialog.h"

#include <algorithm>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

struct SampleRig : Rig {
    TempFolder disk;
    SampleRig() {
        writeTone(disk.at("Drums/kick_01.wav"), 0.42, 60.0);
        writeTone(disk.at("Drums/kick_02.wav"), 0.40, 55.0);
        writeTone(disk.at("Drums/Snares/snare tight.wav"), 0.25);
        writeTone(disk.at("人声/啊 长音.wav"), 1.5);
        writeTone(disk.at("Loops/House 120bpm.wav"), 4.0);
        writeMidi(disk.at("MIDI/scale.mid"));
        REQUIRE(disk.at("Loops/notes.txt").replaceWithText("not a sound"));
        REQUIRE(disk.at("Loops/broken.wav").replaceWithText("RIFF, but no more than that"));
    }
    BrowserTree& addFolder() {
        REQUIRE(session->run("library_folder_add", {{"folder", fromJuce(disk.file.getFullPathName())}}));
        openTab(3);
        REQUIRE(waitUntil([&] { return isShown("browser.samples") && tree("samples").rowOf(folderKey(disk.at("Drums"))) >= 0; }));
        return tree("samples");
    }
};

}  // namespace

TEST_CASE("a folder is read in the background and shows what is in it") {
    SampleRig r;
    auto& tree = r.addFolder();
    CHECK(tree.isOpen(folderKey(r.disk.file)));                     // the only one is open at once
    CHECK(tree.itemAt(tree.rowOf(folderKey(r.disk.file))).row.detail == "7");
    CHECK(tree.rowOf(folderKey(r.disk.at("人声"))) >= 0);

    tree.setOpen(folderKey(r.disk.at("Drums")), true, false);
    CHECK(tree.rowOf(folderKey(r.disk.at("Drums/Snares"))) < tree.rowOf(fileKey(r.disk.at("Drums/kick_01.wav"))));
    const auto detail = [&](const char* path) { return tree.rowAt(tree.rowOf(fileKey(r.disk.at(path)))).detail; };
    CHECK(r.waitUntil([&] { return detail("Drums/kick_01.wav") == "0.42 s"; }));

    tree.setOpen(folderKey(r.disk.at("Loops")), true, false);
    CHECK(tree.rowOf(fileKey(r.disk.at("Loops/notes.txt"))) < 0);
    CHECK(r.waitUntil([&] { return detail("Loops/House 120bpm.wav") == "120 BPM"; }));
    CHECK(r.waitUntil([&] { return detail("Loops/broken.wav") == "damaged"; }));
}

TEST_CASE("new files appear by themselves, and folders can be taken out again") {
    SampleRig r;
    auto& tree = r.addFolder();
    tree.setOpen(folderKey(r.disk.at("Drums")), true, false);
    writeTone(r.disk.at("Drums/clap.wav"), 0.2);
    CHECK(r.waitUntil([&] { return tree.rowOf(fileKey(r.disk.at("Drums/clap.wav"))) >= 0; }, 2500));
    CHECK(tree.isOpen(folderKey(r.disk.at("Drums"))));

    r.click(tree, folderKey(r.disk.file));
    CHECK(r.act("edit.delete"));
    CHECK(r.waitUntil([&] { return r.isShown("browser.first_folder"); }));
    CHECK(r.disk.at("Drums/clap.wav").existsAsFile());              // only out of the list, not off the disk
}

TEST_CASE("a folder that has gone says so") {
    SampleRig r;
    TempFolder other;
    const auto gone = other.at("Unplugged");
    REQUIRE(r.session->run("library_folder_add", {{"folder", fromJuce(r.disk.file.getFullPathName())}}));
    r.session->settings().set("library.folders", Json::array({fromJuce(r.disk.file.getFullPathName()), fromJuce(gone.getFullPathName())}));
    r.openTab(3);
    REQUIRE(r.waitUntil([&] { return r.isShown("browser.samples") && r.tree("samples").rowOf(folderKey(gone)) >= 0; }));
    auto& tree = r.tree("samples");
    CHECK(tree.itemAt(tree.rowOf(folderKey(gone))).row.dim);
    r.click(tree, folderKey(gone));
    CHECK(r.act("edit.delete"));
    CHECK(r.waitUntil([&] { return tree.rowOf(folderKey(gone)) < 0; }));
}

TEST_CASE("folders are chosen in a dialog or dropped onto the browser") {
    SampleRig r;
    const auto real = browser::folderDialog().open;
    browser::folderDialog().open = [&](const std::string&, const juce::File&, browser::FoldersChosen done) { done({r.disk.at("Drums"), r.disk.at("Loops")}); };
    r.openTab(3);
    const auto button = r.view("browser.first_folder").areaIn(r.root);
    r.input.click(button.cx(), button.cy());
    browser::folderDialog().open = real;
    REQUIRE(r.waitUntil([&] { return r.isShown("browser.samples") && r.tree("samples").rowCount() >= 2; }));

    auto& target = dynamic_cast<DropTarget&>(*r.panel);
    DragItem file{"file", {{"path", fromJuce(r.disk.at("Drums/kick_01.wav").getFullPathName())}}, "kick", "file-audio", {}};
    CHECK_FALSE(target.canDrop(file, 10, 10));
    const auto path = fromJuce(r.disk.at("人声").getFullPathName());
    DragItem folder{"file", {{"path", path}, {"paths", Json::array({path})}}, "folder", "folder", {}};
    CHECK(target.canDrop(folder, 10, 10));
    target.drop(folder, 10, 10);
    CHECK(r.waitUntil([&] { return r.tree("samples").rowOf(folderKey(r.disk.at("人声"))) >= 0; }));
}

TEST_CASE("samples are found while they are typed, wherever they are") {
    SampleRig r;
    r.addFolder();
    r.openTab(0);
    r.type("kick");
    const auto kick = fileKey(r.disk.at("Drums/kick_01.wav"));
    REQUIRE(r.waitUntil([&] { return r.isShown("browser.results") && r.tree("results").rowOf(kick) >= 0; }));
    CHECK(r.tree("results").rowOf(fileKey(r.disk.at("Drums/Snares/snare tight.wav"))) < 0);

    // Words may be anywhere in the path, and Chinese names are found by pinyin.
    r.act("view.search_browser");
    r.input.type("drums tight");
    CHECK(r.waitUntil([&] { return r.isShown("browser.results") && r.tree("results").rowOf(fileKey(r.disk.at("Drums/Snares/snare tight.wav"))) >= 0; }));
    r.act("view.search_browser");
    r.input.type("changyin");
    CHECK(r.waitUntil([&] { return r.isShown("browser.results") && r.tree("results").rowOf(fileKey(r.disk.at("人声/啊 长音.wav"))) >= 0; }));
}

TEST_CASE("files that are still being read join a search that is open") {
    SampleRig r;
    r.type("kick");
    REQUIRE(r.session->run("library_folder_add", {{"folder", fromJuce(r.disk.file.getFullPathName())}}));
    CHECK(r.waitUntil([&] { return r.isShown("browser.results") && r.tree("results").rowOf(fileKey(r.disk.at("Drums/kick_01.wav"))) >= 0; }));
}

TEST_CASE("a double click puts a sample at the playhead") {
    SampleRig r;
    auto& tree = r.addFolder();
    tree.setOpen(folderKey(r.disk.at("Drums")), true, false);
    r.ui.engine().setPosition(kTicksPerBeat * 8);
    r.run(3);
    r.click(tree, fileKey(r.disk.at("Drums/kick_01.wav")), 2);
    REQUIRE(r.waitUntil([&] { return !r.ui.project().tracks.empty() && !r.ui.project().tracks.front()->clips.empty(); }));
    const Track& track = *r.ui.project().tracks.front();
    CHECK(track.type == TrackType::audio);
    CHECK(track.clips.front()->start == kTicksPerBeat * 8);
    CHECK(r.ui.project().media.size() == 1);

    // The next one goes to the same track, when it is the selected one.
    r.ui.editor().track = track.id;
    r.ui.editor().notify();
    r.ui.engine().setPosition(kTicksPerBeat * 16);
    r.run(3);
    r.click(tree, fileKey(r.disk.at("Drums/kick_02.wav")), 2);
    REQUIRE(r.waitUntil([&] { return r.ui.project().media.size() == 2; }));
    CHECK(r.ui.project().tracks.size() == 1);
}

TEST_CASE("files play as they are, loops in the tempo of the song when that is wanted") {
    SampleRig r;
    auto& tree = r.addFolder();
    tree.setOpen(folderKey(r.disk.at("Drums")), true, false);
    tree.setOpen(folderKey(r.disk.at("Loops")), true, false);
    tree.setOpen(folderKey(r.disk.at("MIDI")), true, false);
    const auto kick = fileKey(r.disk.at("Drums/kick_01.wav")), loop = fileKey(r.disk.at("Loops/House 120bpm.wav")), midi = fileKey(r.disk.at("MIDI/scale.mid")), broken = fileKey(r.disk.at("Loops/broken.wav"));
    r.click(tree, kick);
    CHECK(tree.isSounding(kick));
    CHECK(r.waitUntil([&] { return r.ui.engine().isPreviewing(); }));

    REQUIRE(r.waitUntil([&] { return tree.rowAt(tree.rowOf(loop)).detail == "120 BPM"; }));
    r.click(tree, loop);
    REQUIRE(r.isShown("browser.in_tempo"));
    const auto button = r.view("browser.in_tempo").areaIn(r.root);
    r.input.click(button.cx(), button.cy());
    CHECK(r.session->settings().get("library.audition_in_tempo", false));
    CHECK(tree.isSounding(loop));
    CHECK(r.waitUntil([&] { return r.ui.engine().isPreviewing(); }));

    r.click(tree, midi);
    CHECK_FALSE(r.isShown("browser.in_tempo"));
    CHECK(r.waitUntil([&] { return r.ui.engine().isPreviewing(); }));

    r.waitUntil([&] { return tree.rowAt(tree.rowOf(broken)).detail == "damaged"; });
    r.click(tree, broken);
    r.run(10);
    CHECK_FALSE(tree.isSounding(broken));
    CHECK_FALSE(r.view("browser.play").isEnabled());
}

TEST_CASE("several samples are taken together") {
    SampleRig r;
    auto& tree = r.addFolder();
    tree.setOpen(folderKey(r.disk.at("Drums")), true, false);
    const auto one = fileKey(r.disk.at("Drums/kick_01.wav")), two = fileKey(r.disk.at("Drums/kick_02.wav"));
    r.click(tree, one);
    const auto p = r.at(tree, two);
    r.input.click(p.x, p.y, juce::ModifierKeys::shiftModifier);
    r.run(3);
    CHECK(tree.selectedKeys().size() == 2);

    std::string copied;
    const auto real = clipboard();
    clipboard().write = [&](const std::string& text) { copied = text; };
    CHECK(r.act("edit.copy"));
    clipboard() = real;
    CHECK(copied.find("kick_01.wav") != std::string::npos);
    CHECK(copied.find("kick_02.wav") != std::string::npos);

    Catcher other(r.ui);
    r.root.addAndMakeVisible(other);
    other.setBounds(260, 0, 340, 640);
    r.overlay->attach();
    r.overlay->resize();
    r.input.press(p.x, p.y);
    for (int i = 1; i <= 10; ++i) {
        r.input.drag(p.x + 30.0f * static_cast<float>(i), p.y);
        r.frame();
    }
    r.input.release(p.x + 300.0f, p.y);
    REQUIRE(other.got.size() == 1);
    CHECK(other.got.front().data.at("paths").size() == 2);
    r.root.removeChildComponent(&other);
}
