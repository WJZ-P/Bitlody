// What an AI does: direct changes, proposals and their decision, listening before and after.
#include "Rig.h"

#include "core/Edit.h"
#include "core/ProjectJson.h"
#include "ui/SongWatch.h"

using namespace bitlody;
using namespace bitlody::testing;

namespace {

// Proposes to move the first note up by two, to drop the second and to add one at the end.
Proposal& propose(Rig& r) {
    Proposal& p = r.session->proposals().begin("Better", Actor::ai("Claude"));
    REQUIRE(p.doc->edit(EditInfo("Write notes", p.author), [&](Project& song) {
        return edit::editNotes(song, r.editor().clip, [&](MidiContent& m) -> Result<void> {
            m.notes[0].pitch = static_cast<std::uint8_t>(m.notes[0].pitch + 2);
            m.notes.erase(m.notes.begin() + 1);
            Note n;
            n.id = song.makeId<NoteId>();
            n.start = 12 * kStep;
            n.length = kStep;
            n.pitch = 67;
            m.notes.push_back(n);
            return {};
        });
    }).ok());
    p.state = Proposal::State::ready;
    r.session->proposals().touched(p);
    r.settle();
    return p;
}

const char* const kBefore = "60@0+960 62@960+960 64@1920+960";
const char* const kAfter = "62@0+960 64@1920+960 67@2880+240";

void openThree(Rig& r) { r.open({{0, 4 * kStep, 60}, {4 * kStep, 4 * kStep, 62}, {8 * kStep, 4 * kStep, 64}}); }

}  // namespace

TEST_CASE("changes by an AI are marked until the user has looked at them") {
    Rig r;
    openThree(r);
    CHECK_FALSE(r.roll().motion.hasUnseen());
    r.ai("notes_transpose", {{"clip", r.editor().clip.str()}, {"semitones", 2}});
    r.settle();
    CHECK(r.text() == "62@0+960 64@960+960 66@1920+960");
    CHECK(r.roll().motion.hasUnseen());
    const NoteId first = r.notes()[0].id;
    CHECK(r.roll().motion.look(first, 0).unseen);
    r.hover(r.at(2.0 * kStep, 62));                          // for a second: settle() goes on for that long
    CHECK_FALSE(r.roll().motion.look(first, 0).unseen);
    CHECK(r.roll().motion.look(r.notes()[1].id, 0).unseen);
    r.click(r.at(6.0 * kStep, 64));
    CHECK_FALSE(r.roll().motion.look(r.notes()[1].id, 0).unseen);
    r.key("ctrl+z");                                         // what the user undoes is not news from the AI
    CHECK(r.text() == kBefore);
    CHECK_FALSE(r.roll().motion.look(first, 0).unseen);
    CHECK_FALSE(r.roll().motion.look(r.notes()[1].id, 0).unseen);
}

TEST_CASE("an AI never moves the picture or the selection of the user") {
    Rig r;
    openThree(r);
    r.select({1});
    const double start = r.roll().time.targetStart(), top = r.roll().rows.targetStart(), scale = r.roll().time.targetScale();
    r.ai("notes_transpose", {{"clip", r.editor().clip.str()}, {"semitones", 24}});
    r.settle();
    CHECK(r.roll().time.targetStart() == start);
    CHECK(r.roll().time.targetScale() == scale);
    CHECK(r.roll().rows.targetStart() == top);
    CHECK(r.selected() == "86@960+960");
}

TEST_CASE("a proposal is asked about, and accepted as one step") {
    Rig r;
    openThree(r);
    const auto before = r.steps();
    propose(r);
    CHECK(r.text() == kBefore);
    REQUIRE(r.find("roll.proposal.accept") != nullptr);
    REQUIRE(r.find("roll.proposal.accept") != nullptr);
    r.panel->notes().takeFocus();
    SECTION("with Tab") { CHECK(r.key("tab")); }
    SECTION("with the button") { r.click("roll.proposal.accept"); }
    CHECK(r.text() == kAfter);
    CHECK(r.steps() == before + 1);
    CHECK_FALSE(r.find("roll.proposal") != nullptr);
    CHECK_FALSE(r.key("tab"));
    r.command("edit_undo");
    CHECK(r.text() == kBefore);
}

TEST_CASE("a proposal is rejected and leaves nothing behind") {
    Rig r;
    openThree(r);
    const auto before = r.steps();
    propose(r);
    r.select({0});
    r.panel->notes().takeFocus();
    SECTION("with Esc") { CHECK(r.key("esc")); }
    SECTION("with the button") { r.click("roll.proposal.reject"); }
    CHECK(r.text() == kBefore);
    CHECK(r.steps() == before);
    CHECK(r.selected() == "60@0+960");                       // Esc meant the proposal, not the selection
    CHECK_FALSE(r.find("roll.proposal") != nullptr);
    CHECK(r.key("esc"));
    CHECK(r.selected().empty());
}

TEST_CASE("Esc during a drag cancels the drag and not the proposal") {
    Rig r;
    openThree(r);
    propose(r);
    r.press(r.at(10.0 * kStep, 64));
    r.move(r.at(14.0 * kStep, 64));
    CHECK(r.text() != kBefore);
    CHECK(r.key("esc"));
    CHECK(r.text() == kBefore);
    CHECK(r.session->proposals().pending() != nullptr);
    r.release();
}

TEST_CASE("a proposal for another clip is not asked about here") {
    Rig r;
    openThree(r);
    const ClipId other = r.editor().clip;
    r.open({{0, kStep, 60}});
    r.show(other);
    propose(r);
    CHECK(r.find("roll.proposal") != nullptr);
    r.show(r.song().tracks[1]->clips[0]->id);
    CHECK_FALSE(r.find("roll.proposal") != nullptr);
    r.panel->notes().takeFocus();
    CHECK_FALSE(r.key("v"));
}

TEST_CASE("in the dock, which has its own buttons, only listening is left") {
    Rig r;
    View dock(r.ui);
    r.root.addAndMakeVisible(dock);
    dock.setBounds(0, 0, 500, 36);
    View* const tools = r.panel->dockTools();
    REQUIRE(tools != nullptr);
    const int high = r.panel->notes().getHeight();
    dock.addAndMakeVisible(*tools);
    tools->setBounds(0, 0, 500, 36);
    openThree(r);
    CHECK(r.panel->notes().getHeight() > high + 30);         // the row is free now
    propose(r);
    CHECK(r.find("roll.proposal.listen") != nullptr);
    CHECK_FALSE(r.find("roll.proposal.accept") != nullptr);
    r.click("roll.proposal.listen");
    CHECK(r.text() == kAfter);
    r.click("roll.proposal.listen");
    CHECK(r.text() == kBefore);
    r.panel->addAndMakeVisible(*tools);
    r.settle();
}

TEST_CASE("listening puts the proposal into the song for a while, without a trace") {
    Rig r;
    openThree(r);
    propose(r);
    const auto before = r.steps();
    r.panel->notes().takeFocus();
    CHECK(r.key("v"));
    CHECK(r.text() == kAfter);
    CHECK(r.session->engine().transport().playing);
    r.play(0.1);
    CHECK(r.key("v"));                                       // and back, while it goes on playing
    CHECK(r.text() == kBefore);
    CHECK(r.session->engine().transport().playing);
    CHECK(r.key("v"));
    CHECK(r.text() == kAfter);
    SECTION("until the song stops") {
        r.play(0.1);
        r.session->engine().stop();
        r.play(0.1);
        CHECK(r.text() == kBefore);
        CHECK(r.steps() == before);
        CHECK_FALSE(r.doc().inGroup());
        CHECK(r.session->proposals().pending() != nullptr);
    }
    SECTION("until it is accepted") {
        CHECK(r.key("tab"));
        CHECK(r.text() == kAfter);
        CHECK(r.steps() == before + 1);
        CHECK_FALSE(r.doc().inGroup());
        r.command("edit_undo");
        CHECK(r.text() == kBefore);
    }
    SECTION("until it is accepted from somewhere else") {
        r.command("proposal_accept");
        r.play(0.1);
        CHECK(r.text() == kAfter);
        CHECK(r.steps() == before + 1);
        CHECK_FALSE(r.doc().inGroup());
        r.command("edit_undo");
        CHECK(r.text() == kBefore);
    }
    SECTION("until it is rejected") {
        CHECK(r.key("esc"));
        CHECK(r.text() == kBefore);
        CHECK(r.steps() == before);
        CHECK_FALSE(r.doc().inGroup());
    }
    SECTION("until it is rejected from somewhere else") {
        r.command("proposal_reject");
        r.play(0.1);
        CHECK(r.text() == kBefore);
        CHECK(r.steps() == before);
        CHECK_FALSE(r.doc().inGroup());
    }
    SECTION("until the panel is closed") {
        r.panel.reset();
        CHECK(testing::text(r.song().findClip(r.editor().clip)->midi->notes) == kBefore);
        CHECK(r.steps() == before);
        CHECK_FALSE(r.doc().inGroup());
    }
    SECTION("until another song is opened") {
        r.doc().load(Project::createEmpty());
        r.settle();
        CHECK_FALSE(r.doc().inGroup());
        CHECK(r.song().tracks.empty());
    }
}

TEST_CASE("a song that is saved while listening does not contain the proposal") {
    Rig r;
    openThree(r);
    propose(r);
    r.panel->notes().takeFocus();
    CHECK(r.key("v"));
    REQUIRE(r.text() == kAfter);
    const juce::File folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("bitlody-roll-test-" + juce::Uuid().toString());
    const juce::File file = folder.getChildFile("Song.bitlody");
    CHECK(r.session->saveSong(file).ok());
    const auto saved = projectFromJson(Json::parse(file.loadFileAsString().toStdString(), nullptr, false));
    folder.deleteRecursively();
    REQUIRE(saved.ok());
    CHECK(testing::text(saved->findClip(r.editor().clip)->midi->notes) == kBefore);
    CHECK(saved->name == "Song");
    CHECK(r.text() == kAfter);                               // it goes on
    CHECK(r.key("v"));
    CHECK(r.text() == kBefore);
}

TEST_CASE("what is edited while listening stays") {
    Rig r;
    openThree(r);
    propose(r);
    const auto before = r.steps();
    r.panel->notes().takeFocus();
    CHECK(r.key("v"));
    REQUIRE(r.doc().edit(EditInfo("Tempo"), [](Project& p) -> Result<void> {
        p.tempo.front().bpm = 90.0;
        return {};
    }).ok());
    CHECK(r.key("v"));
    CHECK(r.text() == kBefore);
    CHECK(r.song().tempo.front().bpm == 90.0);
    CHECK(r.steps() == before + 1);
    CHECK_FALSE(r.doc().inGroup());
}

TEST_CASE("a change by an AI in the middle of a drag survives the drag and its cancellation") {
    Rig r;
    openThree(r);
    const TrackId other = r.addTrack("Other");
    r.press(r.at(2.0 * kStep, 60));
    r.move(r.at(4.0 * kStep, 65));
    REQUIRE(r.doc().edit(EditInfo("Rename", Actor::ai("Claude")), [&](Project& p) -> Result<void> {
        p.editTrack(other)->name = "Renamed";
        return {};
    }).ok());
    SECTION("released") {
        r.move(r.at(6.0 * kStep, 66));
        r.release();
        CHECK(r.text() != kBefore);
    }
    SECTION("cancelled") {
        CHECK(r.key("esc"));
        r.release();
        CHECK(r.text() == kBefore);
    }
    CHECK(r.song().findTrack(other)->name == "Renamed");
    CHECK_FALSE(r.doc().inGroup());
}
