// Songs and other files: opening, saving, asking before something is lost, dropping files anywhere.
#include "Rig.h"
#include "api/Recovery.h"

using namespace bitlody;
using namespace bitlody::ui;
using namespace bitlody::ui::test;

namespace {

struct Folder {
    juce::File file = juce::File::createTempFile("songs");
    Folder() { file.createDirectory(); }
    ~Folder() { file.deleteRecursively(); }
    juce::File operator[](const char* name) const { return file.getChildFile(name); }
};

// A MIDI file with one bar of notes
void writeMidi(const juce::File& to) {
    juce::MidiMessageSequence notes;
    for (int i = 0; i < 4; ++i) {
        notes.addEvent(juce::MidiMessage::noteOn(1, 60 + i, static_cast<juce::uint8>(100)), i * 96.0);
        notes.addEvent(juce::MidiMessage::noteOff(1, 60 + i), i * 96.0 + 90.0);
    }
    juce::MidiFile midi;
    midi.setTicksPerQuarterNote(96);
    midi.addTrack(notes);
    juce::FileOutputStream out(to);
    midi.writeTo(out);
}

}  // namespace

TEST_CASE("a new song asks before it throws the old one away") {
    Folder folder;
    Rig rig;
    rig.key("ctrl+n");                              // nothing to lose: no question
    CHECK_FALSE(rig.dialogIsOpen());

    rig.addTrack("Precious");
    REQUIRE(rig.session->document().isModified());
    rig.key("ctrl+n");
    REQUIRE(rig.dialogIsOpen());
    CHECK(rig.song().tracks.size() == 1);
    rig.key("esc");
    rig.frames();
    CHECK_FALSE(rig.dialogIsOpen());
    CHECK(rig.song().tracks.size() == 1);

    SECTION("saving first") {
        rig.key("ctrl+n");
        rig.frames();
        rig.click("dialog.2");
        rig.messages();
        REQUIRE(rig.asked.size() == 1);             // it has no file yet
        CHECK(rig.asked[0].question.kind == SongFiles::Question::Kind::saveSong);
        rig.asked[0].answer({folder["mine.txt"]});
        CHECK(folder["mine.bitlody"].existsAsFile());
        CHECK(rig.song().tracks.empty());
        CHECK_FALSE(rig.session->document().isModified());
        CHECK(rig.session->songFile() == juce::File());
    }
    SECTION("giving up in the file chooser keeps the song") {
        rig.key("ctrl+n");
        rig.frames();
        rig.click("dialog.2");
        rig.messages();
        REQUIRE(rig.asked.size() == 1);
        rig.asked[0].answer({});
        CHECK(rig.song().tracks.size() == 1);
        CHECK(rig.session->document().isModified());
    }
    SECTION("not saving") {
        rig.key("ctrl+n");
        rig.frames();
        rig.click("dialog.1");
        rig.messages();
        CHECK(rig.song().tracks.empty());
        CHECK(rig.asked.empty());
    }
}

TEST_CASE("save, save as and open go through the chooser and remember the folder") {
    Folder folder;
    Rig rig;
    rig.addTrack("One");
    rig.key("ctrl+s");
    REQUIRE(rig.asked.size() == 1);
    CHECK(rig.asked[0].question.start.hasFileExtension("bitlody"));
    rig.asked[0].answer({folder["first.bitlody"]});
    CHECK(rig.session->songFile() == folder["first.bitlody"]);
    CHECK_FALSE(rig.session->document().isModified());
    CHECK(rig.toast() != nullptr);

    rig.addTrack("Two");
    rig.key("ctrl+s");                              // it has a file now
    CHECK(rig.asked.size() == 1);
    CHECK_FALSE(rig.session->document().isModified());

    rig.key("ctrl+shift+s");
    REQUIRE(rig.asked.size() == 2);
    rig.asked[1].answer({folder["second.bitlody"]});
    CHECK(rig.session->songFile() == folder["second.bitlody"]);
    rig.addTrack("Three");
    rig.key("ctrl+s");
    CHECK(rig.song().tracks.size() == 3);

    rig.key("ctrl+o");
    REQUIRE(rig.asked.size() == 3);
    CHECK(rig.asked[2].question.start == folder.file);
    rig.asked[2].answer({folder["first.bitlody"]});
    CHECK(rig.song().tracks.size() == 2);
    CHECK(rig.session->songFile() == folder["first.bitlody"]);
}

TEST_CASE("files can be dropped anywhere in the window") {
    Folder folder;
    writeMidi(folder["riff.mid"]);
    Rig rig;
    rig.addTrack("Mine");
    REQUIRE(rig.session->run("song_save_as", {{"path", fromJuce(folder["song.bitlody"].getFullPathName())}}));

    // On the status bar, which has no use for it
    const auto before = rig.song().tracks.size();
    rig.dropFiles({folder["riff.mid"]}, 700, 960);
    CHECK(rig.waitUntil([&] { return rig.song().tracks.size() > before; }));

    // A song asks first, for this one has changes now.
    rig.dropFiles({folder["song.bitlody"]}, 700, 960);
    rig.messages();
    REQUIRE(rig.dialogIsOpen());
    rig.frames();
    rig.click("dialog.1");
    rig.messages();
    CHECK(rig.song().tracks.size() == before);

    // Something it cannot read is not taken.
    folder["notes.txt"].replaceWithText("hello");
    rig.dropFiles({folder["notes.txt"]}, 700, 960);
    CHECK(rig.song().tracks.size() == before);
}

TEST_CASE("recovery chooses an older point and opens it with plug-ins bypassed") {
    Folder folder;
    Rig r(1152, 720, folder.file);
    Project copy = Project::createEmpty();
    copy.name = "Earlier";
    REQUIRE(recovery::write(folder.file, "autosave-ui", 5, copy, {}, {}));
    copy.name = "Later";
    REQUIRE(recovery::write(folder.file, "autosave-ui", 6, copy, {}, {}));
    r.window->files().chooseRecovery();
    r.frames();
    REQUIRE(r.dialogIsOpen());
    r.click("recovery.point");
    r.frames();
    r.key("end");
    r.key("enter");
    r.frames();
    r.click("dialog.2");
    REQUIRE(r.waitUntil([&] { return r.song().name == "Earlier"; }));
    CHECK(r.song().bypassPlugins);
    CHECK(r.session->songFile() == juce::File());
    CHECK(r.session->document().isModified());
    r.window->files().save();
    REQUIRE(r.asked.size() == 1);
    CHECK(r.asked.front().question.kind == SongFiles::Question::Kind::saveSong);
}

TEST_CASE("cancelling the missing file chooser leaves the recording unchanged") {
    Rig r;
    MediaId id;
    REQUIRE(r.session->document().edit({"Missing"}, [&](Project& p) -> Result<void> {
        Media m;
        id = m.id = p.makeId<MediaId>();
        m.file = "missing-take.wav";
        p.media.push_back(m);
        return {};
    }));
    const auto before = r.session->document().snapshot();
    r.window->files().locateMissing();
    r.frames();
    REQUIRE(r.find("relink.media") != nullptr);
    r.click("dialog.1");
    r.messages();
    REQUIRE(r.asked.size() == 1);
    r.asked.front().answer({});
    CHECK(r.session->document().snapshot() == before);
    CHECK(r.song().findMedia(id)->file == "missing-take.wav");
}
