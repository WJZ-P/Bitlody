// The parts around the steps: patterns and their length, the value lane, pages, playing, drops, and what happens when
// the song changes under the hands of the user.
#include "Rig.h"

#include "core/Edit.h"
#include "devices/chip/ChipInstruments.h"
#include "engine/Engine.h"
#include "ui/song/DragItems.h"
#include "ui/stepgrid/StepTools.h"

#include <algorithm>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

bool isShown(const Rig& r, const char* id) {
    return r.find(id) != nullptr;                           // finds only what is visible; isShowing() needs a real window
}

// Opens the menu of a control and picks an entry.
void pick(Rig& r, const char* control, const std::string& entry) {
    r.click(control);
    r.choose(entry);
}

}  // namespace

// ------------------------------------------------------------------------------------- empty states
TEST_CASE("without a pattern the panel says what to do, and does it") {
    Rig r;
    REQUIRE(isShown(r, "steps.empty"));
    CHECK_FALSE(isShown(r, "steps.cells"));
    CHECK_FALSE(r.key("right"));
    const RectF box = r.where("steps.empty");
    // The button is in the lower half of the message.
    View* button = nullptr;
    for (auto* child : r.find("steps.empty")->getChildren())
        if (auto* v = dynamic_cast<View*>(child)) button = v;
    REQUIRE(button != nullptr);
    CHECK(box.contains(button->areaIn(r.root).cx(), button->areaIn(r.root).cy()));
    r.click(gfx::Point{button->areaIn(r.root).cx(), button->areaIn(r.root).cy()});
    REQUIRE(isShown(r, "steps.cells"));
    CHECK(r.song().tracks.size() == 1);
    CHECK(r.clip().length == 2 * kBar);
    r.click(r.at(kKickRow, 0));
    CHECK(r.row(kKick)[0] == 'x');
}

TEST_CASE("an audio clip and an empty track have their own messages") {
    Rig r;
    const TrackId track = r.addTrack("Drums", "drums");
    r.editor().track = track;
    r.editor().notify();
    r.settle();
    CHECK(isShown(r, "steps.empty"));
    const ClipId clip = r.addClip(track, 0, 1);
    r.settle();
    CHECK(isShown(r, "steps.cells"));                       // the selected track has one now
    r.click(r.at(0, 0));
    CHECK(r.editor().clip == clip);                         // whoever changes it has opened it
    r.command("clip_remove", {{"clip", clip.str()}});
    CHECK(isShown(r, "steps.empty"));
}

// ---------------------------------------------------------------------------------------- patterns
TEST_CASE("the patterns of the track can be chosen, made and renamed") {
    Rig r;
    const ClipId first = r.openDrums();
    const ClipId other = r.addClip(r.editor().track, 2, 1, "Break");
    r.settle();
    pick(r, "steps.pattern", "Break");
    CHECK(r.editor().clip == other);
    r.click(r.at(kKickRow, 3));
    CHECK(r.row(kKick) == "---x------------");
    CHECK(r.song().findClip(first)->midi->notes.empty());
    pick(r, "steps.pattern", "New pattern");
    CHECK(r.clip().midi->notes.empty());
    CHECK(r.clip().start >= 3 * kBar);                      // behind the others, because the playhead is in the first one
    CHECK(r.song().tracks[0]->clips.size() == 3);
    pick(r, "steps.pattern", "Duplicate behind this one");
    CHECK(r.song().tracks[0]->clips.size() == 4);
}

TEST_CASE("linked clips are one pattern") {
    Rig r;
    const ClipId first = r.openDrums();
    r.command("clip_duplicate", {{"clip", first.str()}, {"linked", true}});
    r.show(first);
    r.click(r.at(kKickRow, 0));
    REQUIRE(r.song().tracks[0]->clips.size() == 2);
    CHECK(r.song().tracks[0]->clips[1]->midi->notes.size() == 1);
    r.click("steps.pattern");
    const auto items = r.menu();
    CHECK(std::count_if(items.begin(), items.end(), [](const MenuItem& i) { return i.checked; }) == 1);
    CHECK(items[0].shortcut == "\xC3\x97" "2");
    r.choose("Change only this place");
    r.click(r.at(kKickRow, 4));
    CHECK(r.song().tracks[0]->clips[0]->midi->notes.size() == 2);
    CHECK(r.song().tracks[0]->clips[1]->midi->notes.size() == 1);
}

TEST_CASE("the length of the pattern is that of the clip") {
    Rig r;
    r.openDrums();
    r.note(kKick, 0);
    const auto before = r.undoSteps();
    pick(r, "steps.length", "32 steps");
    CHECK(r.clip().length == 2 * kBar);
    CHECK(r.undoSteps() == before + 1);
    pick(r, "steps.length", "8 steps");
    CHECK(r.clip().length == kBar / 2);
    CHECK(r.cells().cellArea(0, 0).w > 40.0f);              // few steps do not become huge
    CHECK(r.cells().cellArea(0, 0).w < 60.0f);
    pick(r, "steps.length", "Double, with the steps");
    CHECK(r.row(kKick) == "x-------x-------");
    pick(r, "steps.length", "One bar longer");
    CHECK(r.clip().length == 2 * kBar);
    pick(r, "steps.length", "One bar shorter");
    CHECK(r.clip().length == kBar);
    r.click("steps.length");
    CHECK_FALSE(Rig::item(r.menu(), "One bar shorter")->enabled);
}

TEST_CASE("the swing is that of the song") {
    Rig r;
    r.openDrums();
    const RectF field = r.where("steps.swing.value");
    r.drag({field.cx(), field.cy()}, {field.cx(), field.cy() - 30.0f});
    CHECK(r.song().swing > 0.05);
    REQUIRE(r.doc().undo());
    CHECK(r.song().swing == 0.0);
}

TEST_CASE("every groove of the menu can be generated and fills the pattern") {
    Rig r;
    r.openDrums(2);
    REQUIRE(isShown(r, "steps.styles"));
    for (const auto& style : stepgrid::drumStyles()) {
        INFO(style.id);
        const auto made = r.session->run("generate", {{"kind", "drums"}, {"style", style.id}, {"bars", 1}});
        CHECK(made.ok());
    }
    const auto before = r.undoSteps();
    pick(r, "steps.styles", "House");
    CHECK(r.undoSteps() == before + 1);
    CHECK(r.row(kKick) == "x---x---x---x---x---x---x---x---");
    const auto notes = r.clip().midi->notes.size();
    CHECK(notes > 20);
    pick(r, "steps.styles", "House");                       // another take
    CHECK(r.clip().midi->notes.size() > 20);
    CHECK(r.clip().length == 2 * kBar);
}

// -------------------------------------------------------------------------------------------- lane
TEST_CASE("the lane shows and sets what the selected row does") {
    Rig r;
    r.openDrums();
    for (const int i : {0, 4, 8, 12}) r.note(kKick, i * kStep);
    r.click("steps.row36.name");
    const RectF lane = r.where("steps.lane");
    const auto at = [&](int column, float up) { return gfx::Point{r.at(0, column).x, lane.bottom() - 4.0f - up * (lane.h - 10.0f)}; };
    const auto velocities = [&] {
        std::vector<int> out;
        for (const auto& n : r.notes(kKick)) out.push_back(n.velocity);
        return out;
    };
    const auto before = r.undoSteps();
    r.drag(at(0, 0.25f), at(12, 1.0f));
    CHECK(r.undoSteps() == before + 1);
    auto v = velocities();
    CHECK(v[0] < 40);
    CHECK(v[3] == 127);
    CHECK(std::is_sorted(v.begin(), v.end()));

    r.drag(at(0, 0.5f), at(12, 1.0f), kCtrl);               // all like the first
    v = velocities();
    CHECK(v[0] == v[3]);
    r.drag(at(0, 1.0f), at(12, 0.0f), kAlt);                // a straight line
    v = velocities();
    CHECK(v[0] > v[1]);
    CHECK(v[1] - v[2] == Catch::Approx(v[0] - v[1]).margin(2.0));
    r.click(at(0, 0.5f), kAlt);
    CHECK(velocities()[0] == 100);

    r.press(at(4, 0.5f));
    r.move(at(8, 0.1f));
    CHECK(r.key("esc"));
    r.release();
    CHECK(velocities()[1] == v[1]);

    r.click(gfx::Point{r.where("steps.lane.value").cx(), r.where("steps.lane.value").cy()});        // the middle one: chance
    r.press(at(4, 0.5f));
    r.release();
    CHECK(r.notes(kKick)[1].chance == 50);
    CHECK(velocities()[1] == v[1]);
}

TEST_CASE("a change by the wheel in the lane is one step for undo") {
    Rig r;
    r.openDrums();
    r.note(kKick, 0, kStep, 60);
    r.click("steps.row36.name");
    const RectF lane = r.where("steps.lane");
    const auto before = r.undoSteps();
    for (int i = 0; i < 3; ++i) r.input.wheel(r.at(0, 0).x, lane.cy(), 0.0f, 120.0f / 256.0f, juce::ModifierKeys(kAlt));
    r.settle();
    CHECK(r.notes(kKick)[0].velocity == 75);
    CHECK(r.undoSteps() == before + 1);
    // At the top nothing changes any more, and nothing is added to the history.
    for (int i = 0; i < 20; ++i) r.input.wheel(r.at(0, 0).x, lane.cy(), 0.0f, 120.0f / 256.0f, juce::ModifierKeys(kAlt));
    r.run(1.0);
    const auto top = r.undoSteps();
    r.wheel({r.at(0, 0).x, lane.cy()}, 0.0f, 1.0f, kAlt);
    CHECK(r.notes(kKick)[0].velocity == 127);
    CHECK(r.undoSteps() == top);
}

// ------------------------------------------------------------------------------------------- pages
TEST_CASE("a long pattern is cut into pages that turn by wheel, key and click") {
    Rig r;
    r.openDrums(8);                                         // 128 steps
    const float cell = r.cells().cellArea(0, 1).x - r.cells().cellArea(0, 0).x;
    CHECK(cell >= 17.0f);
    const auto visible = [&](int column) { const RectF c = r.cells().cellArea(0, column); return c.x > -1.0f && c.right() < r.cells().area().w + 1.0f; };
    CHECK(visible(0));
    CHECK_FALSE(visible(127));
    r.panel->grabKeyboardFocus();
    CHECK(r.key("pagedown"));
    CHECK_FALSE(visible(0));
    CHECK(r.key("pageup"));
    CHECK(visible(0));
    r.wheel(r.at(0, 4), 0.0f, -1.0f, kShift);
    CHECK_FALSE(visible(0));
    r.run(0.5);
    const RectF pages = r.where("steps.pages");
    r.click(gfx::Point{pages.x + 10.0f, pages.bottom() - 7.0f});
    CHECK(visible(0));
    // Closer: fewer steps on a page.
    r.wheel(r.at(0, 4), 0.0f, 1.0f, kCtrl);
    CHECK(r.cells().cellArea(0, 1).x - r.cells().cellArea(0, 0).x > cell * 1.5f);
    // The cursor takes the page along.
    for (int i = 0; i < 3; ++i) r.key("left");
    CHECK(visible(126));
}

TEST_CASE("painting at the edge goes on to the next page") {
    Rig r;
    r.openDrums(8);
    r.press(r.at(0, 28));
    const RectF cells = r.cells().areaIn(r.root);
    r.move({cells.right() - 7.0f, r.at(0, 0).y});
    for (int i = 0; i < 80; ++i) {
        r.ui.requestFrame();
        r.frame();
    }
    r.release();
    const std::string row = r.row(kKick);
    CHECK(row[27] == '-');
    CHECK(row[28] == 'x');
    CHECK(std::count(row.begin(), row.end(), 'x') > 10);
    CHECK(row.find('x') == 28);
    CHECK(row.find('-', 28) > 38);                          // without holes
}

TEST_CASE("the picture follows the playhead unless the user looks elsewhere") {
    Rig r;
    r.openDrums(8);
    const auto first = [&] { return r.cells().cellArea(0, 0).x; };
    const float start = first();
    r.session->engine().playFrom(5 * kBar);
    r.play(0.6);
    CHECK(first() < start - 100.0f);
    for (int i = 0; i < 8; ++i) r.input.key(juce::KeyPress(juce::KeyPress::pageUpKey));      // key() waits for the end of the motion
    r.play(0.4);
    CHECK(first() == start);
    r.session->engine().stop();
    r.play(0.1);
    r.editor().followPlayhead = false;
    r.session->engine().playFrom(5 * kBar);
    r.play(0.6);
    CHECK(first() == start);
    r.session->engine().stop();
}

TEST_CASE("the ruler puts the playhead on a step") {
    Rig r;
    r.openDrums();
    const RectF ruler = r.where("steps.ruler");
    r.click(gfx::Point{r.at(0, 6).x, ruler.cy()});
    r.session->engine().pump(64);
    CHECK(r.session->engine().transport().tick == Catch::Approx(6.0 * kStep).margin(1.0));
}

// ------------------------------------------------------------------------------------------- drops
TEST_CASE("a sample that is dropped on a row becomes the sound of its pad") {
    Rig r;
    r.openDrums();
    const juce::File file = juce::File::createTempFile(".wav");
    AudioData tone;
    tone.sampleRate = 44100.0;
    tone.channels.emplace_back(4410, 0.25f);
    REQUIRE(writeAudioFile(tone, file, "wav16"));
    const DragItem item = fileDrag(r.ui, {file});
    auto* target = dynamic_cast<DropTarget*>(r.panel.get());
    REQUIRE(target != nullptr);
    const DeviceId drums = r.song().findTrack(r.editor().track)->devices[0]->id;
    const auto pads = [&] { return drumPadSettings(*r.song().findDevice(drums)->state); };

    const auto kick = r.at(kKickRow, 3);
    CHECK(target->canDrop(item, kick.x, kick.y));
    CHECK_FALSE(target->canDrop(item, kick.x, 2.0f));       // on the toolbar
    target->drop(item, kick.x, kick.y);
    REQUIRE(r.waitUntil([&] { return !pads()[0].sample.empty(); }));
    r.settle();
    CHECK(pads()[0].name == file.getFileNameWithoutExtension().toStdString());
    CHECK(r.undoSteps() > 0);

    // Not everything that can be dragged is a sound.
    DragItem preset;
    preset.kind = "device";
    preset.data = {{"device", "chip"}};
    CHECK_FALSE(target->canDrop(preset, kick.x, kick.y));
    target->dragLeft();
    file.deleteFile();
}

// ------------------------------------------------------------------------------- melodies and others
TEST_CASE("the steps of a melody are its notes") {
    Rig r;
    const TrackId track = r.addTrack("Bass", "chip");
    r.show(r.addClip(track, 0, 1));
    r.note(48, 0, 4 * kStep);
    CHECK(isShown(r, "steps.row48.name"));
    CHECK_FALSE(isShown(r, "steps.styles"));                // grooves are for drums
    r.click("steps.used");
    CHECK(isShown(r, "steps.row48.name"));
    CHECK(r.find("steps.row50.name") == nullptr);
    const RectF row = r.where("steps.row48.name");
    r.click(gfx::Point{r.at(0, 8).x, row.cy()});
    CHECK(r.row(48) == "x-------x-------");
    CHECK(r.notes(48)[0].length == 4 * kStep);              // untouched
}

// -------------------------------------------------------------------------------- others at the song
TEST_CASE("what an AI writes is there at once, and a proposal is only shown") {
    Rig r;
    const ClipId clip = r.openDrums();
    r.ai("notes_write", {{"clip", clip.str()}, {"text", "kick: x---x---x---x---"}});
    r.settle();
    CHECK(r.row(kKick) == "x---x---x---x---");
    Proposal& p = r.session->proposals().begin("Better", Actor::ai("Claude"));
    REQUIRE(p.doc->edit(EditInfo("Write", p.author), [&](Project& song) {
        return edit::editNotes(song, clip, [&](MidiContent& m) -> Result<void> {
            m.notes.erase(m.notes.begin());
            Note n;
            n.pitch = 81;                                   // no pad has it
            n.start = 3 * kStep;
            m.notes.push_back(n);
            return {};
        });
    }));
    p.state = Proposal::State::ready;
    r.session->proposals().touched(p);
    r.settle();
    CHECK(r.row(kKick) == "x---x---x---x---");
    CHECK(isShown(r, "steps.row81.name"));                  // a row to show it in
    REQUIRE(r.session->proposals().reject(p.id));
    r.settle();
    CHECK(r.find("steps.row81.name") == nullptr);
}

TEST_CASE("the clip or its track may go away at any time") {
    Rig r;
    const ClipId clip = r.openDrums();
    const TrackId track = r.editor().track;
    SECTION("while painting") {
        r.press(r.at(kKickRow, 0));
        r.move(r.at(kKickRow, 4));
        REQUIRE(r.session->run("clip_remove", {{"clip", clip.str()}}));
        r.move(r.at(kKickRow, 7));
        r.release();
    }
    SECTION("while setting a velocity") {
        r.note(kKick, 0);
        const auto p = r.at(kKickRow, 0);
        r.press(p);
        r.move({p.x, p.y - 20.0f});
        REQUIRE(r.session->run("track_remove", {{"track", track.str()}}));
        r.move({p.x, p.y - 40.0f});
        r.release();
    }
    SECTION("while a pad is held") {
        const RectF name = r.where("steps.row36.name");
        r.press({name.cx(), name.cy()});
        REQUIRE(r.session->run("track_remove", {{"track", track.str()}}));
        r.run(0.2);
        r.release();
    }
    SECTION("while a menu is open") {
        r.click("steps.row36.name", kRight);
        const auto items = r.menu();
        REQUIRE(r.session->run("track_remove", {{"track", track.str()}}));
        r.settle();
        const std::function<void(const std::vector<MenuItem>&)> all = [&](const std::vector<MenuItem>& list) {
            for (const auto& i : list) {
                if (i.action && i.text != "Edit the sound") i.action();
                all(i.submenu);
            }
        };
        all(items);
        r.ui.overlay->close();
    }
    SECTION("while the Euclidean box is open") {
        r.click("steps.row36.name", kRight);
        r.choose("Euclidean rhythm...");
        REQUIRE(r.session->run("track_remove", {{"track", track.str()}}));
        r.settle();
        const RectF hits = r.where("steps.euclid.hits");
        r.drag({hits.cx(), hits.cy()}, {hits.cx(), hits.cy() - 60.0f});
        r.key("esc");
    }
    r.settle();
    CHECK(r.song().findClip(clip) == nullptr);
    CHECK(isShown(r, "steps.empty"));
    CHECK_FALSE(r.doc().inGroup());
}

TEST_CASE("the panel can be closed in the middle of everything") {
    Rig r;
    r.openDrums();
    r.click("steps.row36.name", kRight);
    r.choose("Euclidean rhythm...");
    r.panel.reset();
    r.settle();
    r.key("esc");
    r.settle();
    CHECK_FALSE(r.doc().inGroup());

    Rig s;
    s.openDrums();
    s.press(s.at(kKickRow, 0));
    s.panel.reset();
    s.settle();
    CHECK_FALSE(s.doc().inGroup());
    CHECK(s.row(kKick)[0] == 'x');
}

TEST_CASE("the panel copes with every size and language") {
    Rig r;
    r.openDrums(4);
    r.note(kKick, 0);
    for (const bool chinese : {true, false})
        for (const auto [width, height] : {std::pair{2400, 900}, std::pair{600, 240}, std::pair{320, 180}, std::pair{160, 90}, std::pair{40, 30}, std::pair{1100, 420}}) {
            r.ui.chinese = chinese;
            r.panel->setBounds(0, 0, width, height);
            r.run(0.1);
        }
    r.settle();
    CHECK(r.row(kKick)[0] == 'x');
}
