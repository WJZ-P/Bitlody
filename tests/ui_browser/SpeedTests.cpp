// The browser has to stay out of the way: with a large song, thousands of samples and while something plays.
#include "support/Patience.h"
#include "Rig.h"

#include "core/Edit.h"

#include <algorithm>
#include <iostream>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

// 100 tracks, 2,000 clips, 50,000 notes
Project largeSong() {
    Project p = Project::createEmpty();
    for (int i = 0; i < 100; ++i) {
        edit::NewTrack t;
        t.type = TrackType::instrument;
        t.name = "Track " + std::to_string(i + 1);
        Track* const track = p.editTrack(*edit::addTrack(p, t));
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

#ifdef NDEBUG
const double kBudget = 1.5 * bitlody::testing::slowness();                  // milliseconds
#else
const double kBudget = 15.0 * bitlody::testing::slowness();                 // without optimisation, for finding what has become much slower
#endif

// The machine does other things as well, so the best of many pictures counts.
double best(Rig& r, int count, const std::function<void(int)>& before) {
    double ms = 1000.0;
    for (int i = 0; i < count; ++i) {
        before(i);
        r.frame();
        ms = std::min(ms, r.frames.lastMs());
    }
    return ms;
}

}  // namespace

TEST_CASE("large songs and long lists draw within the budget", "[speed]") {
    Rig r;
    r.doc().load(largeSong());
    r.openTab(5);
    auto& tree = r.tree("song");
    for (const auto& t : r.ui.project().tracks) tree.setOpen("group:track:" + t->id.str(), true, false);
    REQUIRE(tree.rowCount() == 2100);
    const auto place = tree.areaIn(r.root);
    const double scrolling = best(r, 60, [&](int i) { r.input.wheel(place.cx(), place.cy(), 0.0f, i % 2 == 0 ? -0.6f : 0.4f); });

    // Somebody moves clips meanwhile: the list follows, but not for every step of the mouse.
    const ClipId clip = r.ui.project().tracks.front()->clips.back()->id;
    double worst = 0.0, sum = 0.0;
    for (int i = 0; i < 60; ++i) {
        REQUIRE(r.ui.edit("Move", "move", [&](Project& p) { p.editClip(clip)->start += kTicks16th; }));
        r.frame();
        worst = std::max(worst, r.frames.lastMs());
        sum += r.frames.lastMs();
    }
    r.openTab(0);
    auto& sounds = r.tree("instruments");
    const double hovering = best(r, 60, [&](int i) { r.input.move(place.cx(), place.y + static_cast<float>(i * 7 % 400)); });
    r.click(sounds, preset("chip", "Square One"));
    const double listening = best(r, 60, [](int) {});
    std::cout << "browser, best frame in ms: scrolling 2,100 rows " << scrolling << ", hovering " << hovering << ", listening " << listening << "; song edited every frame: mean " << sum / 60.0 << ", worst " << worst << "\n";
    CHECK(scrolling < kBudget);
    CHECK(hovering < kBudget);
    CHECK(listening < kBudget);
    CHECK(sum / 60.0 < kBudget);
}

TEST_CASE("typing is answered at once in a large song", "[speed]") {
    Rig r;
    r.doc().load(largeSong());
    r.type("c");                                    // the first letter collects everything
    double slowest = 0.0;
    for (const char* letter : {"l", "i", "p", " ", "1"}) {
        const auto start = juce::Time::getMillisecondCounterHiRes();
        r.input.type(letter);
        slowest = std::max(slowest, juce::Time::getMillisecondCounterHiRes() - start);
        r.frame();
    }
    std::cout << "browser, a letter in the search takes at most " << slowest << " ms with 2,000 clips and all sounds\n";
    CHECK(slowest < 16.0 * kBudget / 1.5);
    CHECK(r.tree("results").rowCount() > 0);
}

TEST_CASE("thousands of files are no burden", "[speed]") {
    Rig r;
    TempFolder disk;
    constexpr int kFolders = 20, kFiles = 100;
    for (int f = 0; f < kFolders; ++f) {
        const auto folder = disk.at("Pack " + std::to_string(f));
        REQUIRE(folder.createDirectory());
        for (int i = 0; i < kFiles; ++i) REQUIRE(folder.getChildFile("Loop " + juce::String(i) + ".wav").create());
    }
    REQUIRE(r.session->run("library_folder_add", {{"folder", fromJuce(disk.file.getFullPathName())}}));
    r.openTab(3);
    double worst = 0.0;
    REQUIRE(r.waitUntil([&] {
        worst = std::max(worst, r.frames.lastMs());
        return r.isShown("browser.samples") && r.tree("samples").rowCount() > kFolders;
    }, 4000));
    auto& tree = r.tree("samples");
    for (int f = 0; f < kFolders; ++f) tree.setOpen(folderKey(disk.at("Pack " + std::to_string(f))), true, false);
    CHECK(tree.rowCount() == 1 + kFolders + kFolders * kFiles);
    const auto place = tree.areaIn(r.root);
    const double scrolling = best(r, 60, [&](int i) { r.input.wheel(place.cx(), place.cy(), 0.0f, i % 2 == 0 ? -3.0f : 1.0f); });
    std::cout << "browser, 2,000 files: scrolling " << scrolling << " ms, slowest frame while reading " << worst << " ms\n";
    CHECK(scrolling < kBudget);
}

TEST_CASE("a browser in which nothing happens asks for no frames", "[speed]") {
    Rig r;
    r.click(r.tree("instruments"), preset("chip", "Square One"));
    r.press(juce::KeyPress::escapeKey);             // stop the sound
    r.input.move(400.0f, 300.0f);
    r.run(120);
    int asked = 0;
    for (int i = 0; i < 60; ++i) {
        r.ui.frameRequested = false;
        r.ui.now += 1.0 / 60.0;
        tickTree(r.root, 1.0 / 60.0);
        juce::MessageManager::getInstance()->runDispatchLoopUntil(2);
        asked += r.ui.frameRequested ? 1 : 0;
    }
    CHECK(asked <= 1);
}
