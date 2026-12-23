// A large song must not make the device chain slow, and a chain in which nothing moves must not cost anything.
#define BITLODY_NOALLOC_IMPLEMENTATION
#include "support/Patience.h"
#include "support/NoAlloc.h"

#include "Rig.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <typeinfo>
#include <utility>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

// 100 tracks with four devices each, 2,000 clips, 50,000 notes. The first track is the one that is looked at: a long
// chain with everything that draws much.
void fill(Rig& r, const std::vector<std::string>& shown) {
    REQUIRE(r.doc().edit(EditInfo("Large song"), [&](Project& p) -> Result<void> {
        const auto role = devices::roles(r.ui);
        p.tracks.clear();
        for (int t = 0; t < 100; ++t) {
            edit::NewTrack made;
            made.type = TrackType::instrument;
            made.name = "Track " + std::to_string(t + 1);
            const auto id = edit::addTrack(p, made);
            if (!id) return id.error();
            for (const auto& type : t == 0 ? shown : std::vector<std::string>{"chip", "eq", "compressor", "delay"})
                if (const auto d = edit::addDevice(p, *id, makeDevice(*findDeviceSpec(type)), role); !d) return d.error();
            Track* track = p.editTrack(*id);
            for (int c = 0; c < 20; ++c) {
                Clip clip;
                clip.id = p.makeId<ClipId>();
                clip.start = c * 4 * kTicksPerBeat;
                clip.length = 4 * kTicksPerBeat;
                for (int n = 0; n < 25; ++n) {
                    Note note;
                    note.id = p.makeId<NoteId>();
                    note.start = n * kTicksPerBeat / 8;
                    note.length = kTicksPerBeat / 8;
                    note.pitch = static_cast<std::uint8_t>(48 + (n * 5 + t) % 24);
                    clip.midi.edit().notes.push_back(note);
                }
                track->clips.push_back(std::move(clip));
            }
        }
        return {};
    }));
    r.select(r.doc().project().tracks.front()->id);
    r.frames(60);
}

struct Timing { double best = 1000.0, median = 0.0; };

// The machine may be busy with other things, so the best of many frames counts.
Timing timeOf(Rig& r, int frames, const std::function<void(int)>& before) {
    std::vector<double> ms;
    for (int i = 0; i < frames; ++i) {
        before(i);
        r.ui.now += 1.0 / 60.0;
        r.draw(true);
        ms.push_back(r.maker.lastMs());
    }
    std::sort(ms.begin(), ms.end());
    return {ms.front(), ms[ms.size() / 2]};
}

#ifdef NDEBUG
const double kBudget = 1.5 * bitlody::testing::slowness();                             // milliseconds
#else
const double kBudget = 15.0 * bitlody::testing::slowness();                            // without optimisation, for finding what has become much slower
#endif

const std::vector<std::vector<std::string>> kChains = {
    {"poly", "eq", "compressor", "delay", "reverb", "chorus", "limiter"},
    {"arp", "chip", "saturator", "crusher", "phaser", "stereo", "gate"},
    {"drums", "lofi", "ducker", "stutter", "tremolo", "filter", "flanger"},
    {"fm", "transient", "eq", "eq", "eq"},
};

// Which views ask for another frame although nothing happens: for the message of a failed test.
void restless(UiContext& ui, View& view, std::string& out) {
    ui.frameRequested = false;
    view.tick(1.0 / 60.0);
    if (ui.frameRequested) out += " " + (view.id.empty() ? std::string(typeid(view).name()) : view.id);
    for (auto* child : view.getChildren())
        if (auto* v = dynamic_cast<View*>(child); v != nullptr && v->isVisible()) restless(ui, *v, out);
}

// Which views allocate while they draw, for the message of a failed test.
void greedy(View& view, gfx::Canvas& canvas, std::string& out) {
    int count = 0;
    view.draw(canvas);
    {
        const NoAllocScope scope;
        view.draw(canvas);
        view.drawOver(canvas);
        count = scope.count();
    }
    if (count > 0) out += " " + (view.id.empty() ? std::string(typeid(view).name()) : view.id) + ":" + std::to_string(count);
    for (auto* child : view.getChildren())
        if (auto* v = dynamic_cast<View*>(child); v != nullptr && v->isVisible()) greedy(*v, canvas, out);
}

}  // namespace

TEST_CASE("a frame with a large song stays within its budget", "[speed]") {
    std::string report;
    for (const auto& devices : kChains) {
        Rig r(1720);
        fill(r, devices);
        std::size_t clips = 0, notes = 0;
        for (const auto& t : r.doc().project().tracks)
            for (const auto& c : t->clips) {
                ++clips;
                notes += c->midi->notes.size();
            }
        REQUIRE(r.doc().project().tracks.size() == 100);
        REQUIRE(clips == 2000);
        REQUIRE(notes == 50000);

        Engine& engine = r.session->engine();
        engine.play();
        const auto play = [&](int) { engine.pump(static_cast<int>(engine.sampleRate() / 60.0)); };
        timeOf(r, 20, play);
        const Timing playing = timeOf(r, 60, play);
        const Timing scrolling = timeOf(r, 60, [&](int i) {
            play(i);
            r.input.wheel(600.0f, 200.0f, 0.0f, i < 30 ? -0.7f : 0.7f);
        });
        engine.stop();
        // A knob in the first device: every move is an edit of the song.
        const std::string knob = "device." + r.doc().project().tracks.front()->devices[0]->id.str() + "." + (devices[0] == "arp" ? "gate" : devices[0] == "drums" ? "volume" : devices[0] == "fm" ? "feedback" : "cutoff");
        const auto p = r.centre(knob);
        r.input.press(p.x, p.y - 6.0f);
        const Timing turning = timeOf(r, 60, [&](int i) { r.input.drag(p.x, p.y - 6.0f - static_cast<float>(i % 40)); });
        r.input.release(p.x, p.y - 20.0f);
        report += devices[0] + "...: playing " + std::to_string(playing.best) + "/" + std::to_string(playing.median) + ", scrolling " + std::to_string(scrolling.best) + "/" + std::to_string(scrolling.median) + ", turning a knob " + std::to_string(turning.best) + "/" + std::to_string(turning.median) + "\n";
        INFO(devices[0]);
        CHECK(playing.best < kBudget);
        CHECK(scrolling.best < kBudget);
        CHECK(turning.best < kBudget);
    }
    WARN("best/median of 60 frames in ms\n" << report);
}

TEST_CASE("nothing is drawn while nothing moves", "[speed]") {
    for (const auto& devices : kChains) {
        Rig r(1720);
        fill(r, devices);
        for (int i = 0; i < 120 && r.draw(); ++i) r.ui.now += 1.0 / 60.0;
        INFO(devices[0]);
        int drawn = 0;
        for (int i = 0; i < 30; ++i) {
            r.ui.now += 1.0 / 60.0;
            drawn += r.draw() ? 1 : 0;
        }
        std::string names;
        if (drawn > 0) restless(r.ui, r.root, names);
        INFO("asking for frames:" << names);
        CHECK(drawn == 0);
        // The pointer passes by: a moment later it is quiet again.
        r.input.move(300.0f, 200.0f);
        for (int i = 0; i < 60; ++i) {
            r.ui.now += 1.0 / 60.0;
            r.draw();
        }
        drawn = 0;
        for (int i = 0; i < 30; ++i) {
            r.ui.now += 1.0 / 60.0;
            drawn += r.draw() ? 1 : 0;
        }
        CHECK(drawn == 0);
    }
}

TEST_CASE("frames while playing hardly allocate anything", "[speed]") {
    for (const auto& devices : kChains) {
        Rig r(1720);
        fill(r, devices);
        Engine& engine = r.session->engine();
        engine.play();
        const auto step = [&] {
            engine.pump(static_cast<int>(engine.sampleRate() / 60.0));
            r.ui.now += 1.0 / 60.0;
        };
        for (int i = 0; i < 90; ++i) {                       // everything has reached its size
            step();
            r.draw(true);
        }
        int least = 1 << 30, most = 0;
        for (int i = 0; i < 30; ++i) {
            step();
            const NoAllocScope guard;
            r.draw(true);
            least = std::min(least, guard.count());
            most = std::max(most, guard.count());
        }
        WARN(devices[0] << "...: allocations per frame " << least << " to " << most);
        std::string names;
        gfx::DrawList list;
        list.quads.reserve(20000);
        list.reset(1720, 364, 1.0f, r.ui.theme->window);
        gfx::Canvas canvas(list, r.ui.gfx);
        greedy(r.root, canvas, names);
        INFO("allocating while drawing:" << names);
        CHECK(least < bitlody::testing::allocations(64));                                   // about 24 of them are the canvas itself, which is made for every frame
    }
}
