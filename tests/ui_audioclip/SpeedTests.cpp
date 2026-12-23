// Long recordings and large songs must not make the audio editor slow.
#include "support/Patience.h"
#include "Rig.h"

#include "core/Edit.h"
#include "engine/Engine.h"

#include <algorithm>
#include <functional>
#include <iostream>

using namespace bitlody;
using namespace bitlody::testing;

TEST_CASE("a frame of the audio editor stays within its budget", "[speed]") {
#ifdef NDEBUG
    const double budget = 1.5 * bitlody::testing::slowness();
#else
    const double budget = 15.0 * bitlody::testing::slowness();
#endif
    Rig r(1400, 520);
    const MediaId media = r.addMedia(hits(300.0, 2), "Long");
    ClipId shown;
    // 100 tracks, 2,000 clips and 50,000 notes around it.
    REQUIRE(r.doc().edit(EditInfo("Test"), [&](Project& p) -> Result<void> {
        for (int t = 0; t < 100; ++t) {
            edit::NewTrack options;
            options.type = t == 0 ? TrackType::audio : TrackType::instrument;
            const TrackId track = *edit::addTrack(p, options);
            if (t == 0) {
                edit::NewAudioClip c;
                c.media = media;
                shown = *edit::addAudioClip(p, track, c);
                continue;
            }
            for (int i = 0; i < 20; ++i) {
                Clip c;
                c.id = p.makeId<ClipId>();
                c.start = i * kBar;
                c.length = kBar;
                for (int n = 0; n < 25; ++n) {
                    Note note;
                    note.id = p.makeId<NoteId>();
                    note.start = n * 120;
                    c.midi.edit().notes.push_back(note);
                }
                p.editTrack(track)->clips.push_back(std::move(c));
            }
        }
        return {};
    }));
    r.show(shown);
    REQUIRE(r.waitUntil([&] { return r.find("audio.normalise")->isEnabled(); }));
    r.settle();
    const auto best = [&](const std::function<void(int)>& before) {
        double least = 1.0e9;
        for (int i = 0; i < 90; ++i) {
            before(i);
            r.ui.requestFrame();
            r.frame();
            least = std::min(least, r.frames.lastMs());
        }
        return least;
    };
    const auto p = r.at(40 * kBar);
    const double still = best([](int) {});
    const double zooming = best([&](int i) { r.input.wheel(p.x, p.y, 0.0f, i < 60 ? 0.4f : -0.4f, juce::ModifierKeys(kCtrl)); });
    const double scrolling = best([&](int) { r.input.wheel(p.x, p.y, 0.0f, -0.2f); });
    r.session->engine().playFrom(0);
    const double playing = best([&](int) { r.session->engine().pump(512); });
    r.session->engine().stop();
    std::cout << "audio editor, 5 minutes stereo, best in ms: still " << still << ", zooming " << zooming << ", scrolling " << scrolling << ", playing " << playing << "\n";
    CHECK(still < budget);
    CHECK(zooming < budget);
    CHECK(scrolling < budget);
    CHECK(playing < budget);
}
