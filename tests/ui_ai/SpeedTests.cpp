// A large song and a long conversation must not make the panel slow, and a panel in which nothing happens costs nothing.
#include "support/Patience.h"
#include "Rig.h"

#include "core/Edit.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

// 100 tracks, 2,000 clips, 50,000 notes.
Project largeSong() {
    Project p = Project::createEmpty();
    for (int i = 0; i < 100; ++i) {
        edit::NewTrack t;
        t.type = TrackType::instrument;
        t.name = "Track " + std::to_string(i + 1);
        const TrackId id = *edit::addTrack(p, t);
        Track* track = p.editTrack(id);
        for (int c = 0; c < 20; ++c) {
            Clip clip;
            clip.id = p.makeId<ClipId>();
            clip.type = ClipType::midi;
            clip.name = "Clip " + std::to_string(c + 1);
            clip.start = c * 4 * kTicksPerBeat;
            clip.length = 4 * kTicksPerBeat;
            for (int n = 0; n < 25; ++n) {
                Note note;
                note.id = p.makeId<NoteId>();
                note.start = n * kTicksPerBeat / 8;
                note.length = kTicksPerBeat / 8;
                note.pitch = static_cast<std::uint8_t>(48 + n % 24);
                clip.midi.edit().notes.push_back(note);
            }
            track->clips.push_back(std::move(clip));
        }
    }
    return p;
}

// As long as conversations become when somebody works with it all evening.
void longConversation(Rig& r) {
    assistant::Conversation c;
    c.id = "long";
    c.title = "All evening";
    for (int turn = 0; turn < 60; ++turn) {
        assistant::Turn t;
        t.first = c.entries.size();
        t.edits = 2;
        t.usage = {2000, 20000, 0, 500};
        assistant::Entry user;
        user.kind = assistant::Entry::Kind::user;
        user.text = "Make the bass in the second verse a little busier, but leave the first beat of every bar alone.";
        c.entries.push_back(user);
        for (int i = 0; i < 4; ++i) {
            assistant::Entry a;
            a.kind = assistant::Entry::Kind::action;
            a.command = "notes_write";
            a.title = {"Write notes · Bass", "写入音符 · 贝斯"};
            c.entries.push_back(a);
        }
        assistant::Entry reply;
        reply.text = "Done. I added **six passing notes** in bars 9 to 16:\n\n- eighths before the third beat\n- a small run into bar 13\n- the first beats are as they were\n\nShall I do the same in the last verse?";
        c.entries.push_back(reply);
        c.turns.push_back(t);
    }
    r.assistant().restore(std::move(c));
}

struct Timing { double best, median; };

Timing timeOf(Rig& r, int frames, const std::function<void(int)>& before) {
    std::vector<double> ms;
    for (int i = 0; i < frames; ++i) {
        before(i);
        r.ui.requestFrame();
        r.frame();
        ms.push_back(r.frames->lastMs());
    }
    std::sort(ms.begin(), ms.end());
    return {ms.front(), ms[ms.size() / 2]};
}

#ifdef NDEBUG
const double kBudget = 1.5 * bitlody::testing::slowness();                  // milliseconds
#else
const double kBudget = 15.0 * bitlody::testing::slowness();                 // without optimisation, for finding what has become much slower
#endif

}  // namespace

TEST_CASE("a frame with a large song and a long conversation stays within its budget", "[speed]") {
    const auto script = std::make_shared<Script>();
    script->say("Let me see").hangs = true;
    Rig r(script);
    r.session->document().load(largeSong());
    longConversation(r);
    for (int i = 0; i < 40; ++i) r.command("track_edit", {{"ops", Json::array({Json({{"op", "set"}, {"track", "Track " + std::to_string(i + 1)}, {"volume", "-9dB"}})})}}, "Claude Code");
    r.run(1.0);
    REQUIRE(r.song().tracks.size() == 100);

    const Timing resting = timeOf(r, 120, [](int) {});
    const Timing pointing = timeOf(r, 120, [&](int i) { r.input->move(20.0f + static_cast<float>(i * 2), 100.0f + static_cast<float>(i * 6)); });
    const Timing scrolling = timeOf(r, 120, [&](int i) { r.input->wheel(150.0f, 300.0f, 0.0f, i < 60 ? 0.6f : -0.6f); });
    // Somebody drags a fader: the song changes with every frame.
    const Timing dragging = timeOf(r, 120, [&](int i) {
        r.ui.edit("Volume", "volume", [&](Project& p) { p.editTrack(p.tracks[3]->id)->volumeDb = -0.1 * i; });
    });
    r.ui.doc().endGesture();
    r.click("ai.input");
    r.send("Hello");
    r.until([&] { return r.assistant().phase() == assistant::Phase::writing; });
    const Timing writing = timeOf(r, 120, [&](int) { r.assistant().changed(); });       // as if another word had come
    const Timing typing = timeOf(r, 60, [&](int) { r.input->type("x"); });
    std::cout << "AI panel with 100 tracks and 60 turns, best/median in ms: resting " << resting.best << "/" << resting.median << ", pointing " << pointing.best << "/" << pointing.median << ", scrolling " << scrolling.best << "/" << scrolling.median
              << ", song changes " << dragging.best << "/" << dragging.median << ", writing " << writing.best << "/" << writing.median << ", typing " << typing.best << "/" << typing.median << "\n";
    CHECK(resting.best < kBudget);
    CHECK(pointing.best < kBudget);
    CHECK(scrolling.best < kBudget);
    CHECK(dragging.best < kBudget);
    CHECK(writing.best < kBudget);
    CHECK(typing.best < kBudget);
}

TEST_CASE("nothing is drawn while nothing happens", "[speed]") {
    const auto script = std::make_shared<Script>();
    script->say("Fine.");
    Rig r(script);
    makeSong(r);
    r.click("ai.input");
    r.send("Hello");
    r.settle();
    r.get<TextArea>("ai.input").leaveFocus();               // the caret blinks
    r.command("track_edit", {{"ops", Json::array({Json({{"op", "set"}, {"track", "Bass"}, {"volume", "-9dB"}})})}}, "Claude Code");
    r.run(4.0);                                             // the success indicator stays for a while
    int frames = 0;
    for (int i = 0; i < 240; ++i) {
        juce::MessageManager::getInstance()->runDispatchLoopUntil(1);
        if (r.frame()) ++frames;
    }
    CHECK(frames < 60);                                     // the logo pulses occasionally
}
