// A large song must not make the mixer slow, and a mixer in which nothing moves must not cost anything.
#define BITLODY_NOALLOC_IMPLEMENTATION
#include "support/Patience.h"
#include "support/NoAlloc.h"

#include "Rig.h"

#include "core/Edit.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

// 100 tracks in groups of ten, 2,000 clips, 50,000 notes, sends to four returns, 200 devices.
Project largeSong() {
    const edit::RoleOf role = [](const Device& d) { return d.type == "chip" ? edit::DeviceRole::instrument : edit::DeviceRole::audioEffect; };
    Project p = Project::createEmpty();
    std::vector<TrackId> returns;
    for (int i = 0; i < 4; ++i) {
        edit::NewTrack t;
        t.type = TrackType::fxReturn;
        returns.push_back(*edit::addTrack(p, t));
    }
    TrackId group;
    for (int i = 0; i < 96; ++i) {
        edit::NewTrack t;
        t.type = i % 12 == 0 ? TrackType::group : TrackType::instrument;
        if (i % 12 != 0) t.parent = group;
        const TrackId id = *edit::addTrack(p, t);
        if (i % 12 == 0) {
            group = id;
            continue;
        }
        for (const char* type : {"chip", "eq", "compressor"}) {
            Device d;
            d.type = d.name = type;
            REQUIRE(edit::addDevice(p, id, std::move(d), role));
        }
        for (std::size_t k = 0; k < returns.size(); ++k)
            if ((i + static_cast<int>(k)) % 3 != 0) REQUIRE(edit::setSend(p, id, Send{returns[k], -6.0 - i % 20}));
        Track* track = p.editTrack(id);
        track->volumeDb = -static_cast<double>(i % 24);
        track->pan = (i % 21 - 10) / 10.0;
        track->mute = i % 9 == 0;
        for (int c = 0; c < 23; ++c) {
            Clip clip;
            clip.id = p.makeId<ClipId>();
            clip.type = ClipType::midi;
            clip.name = "Clip";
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

struct Timing { double best, median; };

Timing timeOf(Rig& r, int frames, const std::function<void(int)>& before) {
    std::vector<double> ms;
    for (int i = 0; i < frames; ++i) {
        before(i);
        r.ui.requestFrame();
        r.frame();
        ms.push_back(r.frames.lastMs());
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

TEST_CASE("a frame with a large song stays within its budget", "[speed]") {
    Rig r;
    r.doc().load(largeSong());
    std::size_t clips = 0, notes = 0;
    for (const auto& t : r.song().tracks)
        for (const auto& c : t->clips) {
            ++clips;
            notes += c->midi->notes.size();
        }
    REQUIRE(r.song().tracks.size() == 100);
    REQUIRE(clips >= 2000);
    REQUIRE(notes >= 50000);
    r.settle();

    // Every meter moves.
    const auto play = [&](int frame) {
        int i = 0;
        for (const auto& t : r.song().tracks) {
            const double level = -18.0 + 14.0 * std::sin(frame * 0.21 + i++);
            r.levels[t->id] = levelOf(level, level - 9.0);
        }
    };
    play(0);
    const Timing playing = timeOf(r, 120, play);
    const Timing scrolling = timeOf(r, 120, [&](int i) {
        play(i);
        r.panel->scrollTo(20.0 * i, false);
    });
    r.panel->scrollTo(0.0, false);
    r.frame();
    const std::string first = "mixer." + r.song().tracks[1]->id.str() + ".volume";
    r.press(first);
    const Timing dragging = timeOf(r, 120, [&](int i) {
        play(i);
        r.input.drag(r.where(first).cx(), r.where(first).cy() + static_cast<float>(i % 40));
    });
    r.levels.clear();                                        // while something sounds there are always more frames
    r.release();
    std::cout << "mixer with 100 tracks, best/median of 120 frames in ms: playing " << playing.best << "/" << playing.median << ", scrolling " << scrolling.best << "/" << scrolling.median << ", dragging a fader " << dragging.best << "/" << dragging.median << "\n";
    CHECK(playing.best < kBudget);
    CHECK(scrolling.best < kBudget);
    CHECK(dragging.best < kBudget);
}

TEST_CASE("frames while playing allocate nothing", "[speed]") {
    Rig r;
    r.doc().load(largeSong());
    r.settle();
    const auto play = [&](int frame) {
        int i = 0;
        for (const auto& t : r.song().tracks) {
            const double level = -18.0 + 14.0 * std::sin(frame * 0.21 + i++);
            r.levels[t->id] = levelOf(level, level - 9.0);
        }
    };
    for (int i = 0; i < 90; ++i) {                           // everything has been seen once, all peaks have been reached
        play(i);
        r.ui.requestFrame();
        r.frame();
    }
    const auto count = [&](int frames) {
        int most = 0;
        for (int i = 0; i < frames; ++i) {
            play(i);
            r.ui.requestFrame();
            const NoAllocScope guard;
            r.frame();
            most = std::max(most, guard.count());
        }
        return most;
    };
    const int mixer = count(30);
    // The canvas makes its stacks anew for every frame, as deep as views lie in each other. That is not our doing.
    r.panel->setVisible(false);
    std::vector<std::unique_ptr<View>> nested;
    for (int i = 0; i < 6; ++i) {
        nested.push_back(std::make_unique<View>(r.ui));
        View& parent = i == 0 ? r.root : *nested[static_cast<std::size_t>(i) - 1];
        parent.addAndMakeVisible(*nested.back());
        nested.back()->setBounds(parent.getLocalBounds());
    }
    count(2);
    CHECK(mixer <= bitlody::testing::allocations(count(5)));
    while (!nested.empty()) nested.pop_back();               // from the inside out
}

TEST_CASE("nothing is drawn while nothing moves", "[speed]") {
    Rig r;
    r.doc().load(largeSong());
    r.settle();
    for (int i = 0; i < 30; ++i) CHECK_FALSE(r.frame());
    // The pointer over a strip, a selection, a fader that has been moved: a moment later it is quiet again.
    r.input.move(300.0f, 200.0f);
    CHECK(r.settle() < 60);
    r.click("mixer." + r.song().tracks[1]->id.str() + ".name");
    CHECK_FALSE(r.frame());
    r.drag("mixer." + r.song().tracks[1]->id.str() + ".volume", 0.0f, 12.0f);
    CHECK_FALSE(r.frame());
}

TEST_CASE("only strips that have been in view exist", "[speed]") {
    Rig r;
    r.doc().load(largeSong());
    r.settle();
    int made = 0;
    for (const auto& t : r.song().tracks)
        if (r.panel->strip(t->id) != nullptr) ++made;
    CHECK(made > 5);
    CHECK(made < 20);
}
