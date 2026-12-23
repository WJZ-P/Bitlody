// The parts of the audio editor that need no window: where a recording lies in the song, zooming, and slicing.
#include "Rig.h"

#include "core/Edit.h"
#include "core/TempoMap.h"
#include "devices/Device.h"
#include "ui/audioclip/ClipTime.h"
#include "ui/audioclip/Slicing.h"
#include "ui/audioclip/SongGrid.h"
#include "ui/audioclip/WaveAxis.h"

#include <algorithm>
#include <memory>

using namespace bitlody;
using namespace bitlody::testing;
using namespace bitlody::ui::audioclip;
using Catch::Approx;

namespace {

// At 120 BPM: a beat is half a second, 8 seconds are 4 bars.
std::shared_ptr<const TempoMap> steady() { return std::make_shared<TempoMap>(Project::createEmpty()); }

Clip clipOf(double offset, Tick length) {
    Clip c;
    c.type = ClipType::audio;
    c.start = kBar;
    c.length = length;
    c.audio.offsetSeconds = offset;
    return c;
}

struct Song {
    Project p = Project::createEmpty();
    TrackId track;
    MediaId media;
    ClipId clip;
    Song() {
        edit::NewTrack options;
        options.type = TrackType::audio;
        track = *edit::addTrack(p, options);
        Media m;
        m.id = media = p.makeId<MediaId>();
        m.name = m.file = "loop.wav";
        m.sampleRate = 44100.0;
        m.channels = 1;
        m.frames = 8 * 44100;
        p.media.push_back(m);
        edit::NewAudioClip c;
        c.media = media;
        c.start = kBar;
        clip = *edit::addAudioClip(p, track, c);
    }
    const Clip& now() const { return *p.findClip(clip); }
};

}  // namespace

TEST_CASE("places of a recording and positions in the song belong together") {
    const ClipTime t(steady(), clipOf(1.0, kBar), 8.0);
    CHECK(t.begin() == Approx(1.0));
    CHECK(t.end() == Approx(3.0));
    CHECK(t.placeAt(kBar + 2.0 * kTicksPerBeat) == Approx(2.0));
    CHECK(t.tickAt(2.0) == Approx(kBar + 2.0 * kTicksPerBeat));
    CHECK(t.offsetFor(-4.0) == 0.0);
    CHECK(t.offsetFor(99.0) == 8.0);

    Clip back = clipOf(3.0, kBar);                          // from 3 seconds down to 1
    back.audio.reversed = true;
    const ClipTime r(steady(), back, 8.0);
    CHECK(r.begin() == Approx(5.0));
    CHECK(r.end() == Approx(7.0));
    CHECK(r.filePlace(r.begin()) == Approx(3.0));
    CHECK(r.filePlace(r.end()) == Approx(1.0));
    CHECK(r.offsetFor(5.0) == Approx(3.0));

    Clip loop = clipOf(0.0, kBar);                          // recorded at half the speed
    loop.audio.stretch = StretchMode::stretch;
    loop.audio.bpm = 60.0;
    const ClipTime s(steady(), loop, 8.0);
    CHECK(s.followsTempo());
    CHECK(s.end() == Approx(4.0));
    CHECK(s.tickAt(2.0) == Approx(kBar + 2.0 * kTicksPerBeat));
    CHECK(fadeGain(0.0) == 0.0f);
    CHECK(fadeGain(0.5) == Approx(0.7071f).margin(0.001));
    CHECK(fadeGain(2.0) == Approx(1.0f));
}

TEST_CASE("zooming keeps what is under the pointer, from the whole file to single samples") {
    WaveAxis a;
    a.setWidth(1000.0f);
    a.setRange(0.0, 3600.0, 48000.0);
    a.showAll(false);
    CHECK(a.isWhole());
    const double under = a.placeAt(400.0f);
    for (int i = 0; i < 40; ++i) a.zoomBy(1.15, 400.0f);
    for (int i = 0; i < 200 && a.step(1.0 / 60.0); ++i) CHECK(a.placeAt(400.0f) == Approx(under).margin(a.perUnit()));
    CHECK_FALSE(a.moving());
    for (int i = 0; i < 400; ++i) a.zoomBy(1.15, 400.0f);
    a.finish();
    CHECK(1.0 / (a.perUnit() * 48000.0) == Approx(28.0));   // no closer than this
    CHECK(a.placeAt(400.0f) == Approx(under).epsilon(1.0e-9));
    a.scrollTo(-100.0, false);
    CHECK(a.start() >= -a.perUnit() * 101.0);
    a.scrollTo(1.0e9, false);
    CHECK(a.end() <= 3600.0 + a.perUnit() * 101.0);
    for (int i = 0; i < 400; ++i) a.zoomBy(1.0 / 1.15, 10.0f);
    a.finish();
    CHECK(a.isWhole());
    a.setWidth(500.0f);
    CHECK(a.isWhole());
}

TEST_CASE("lines of the song attract what comes close") {
    const Project song = Project::createEmpty();
    const TempoMap tempo(song);
    EditorState editor;
    editor.grid = kTicksPerBeat;
    SongGrid g;
    g.update(editor, 0.05);                                 // 48 units per beat
    CHECK(g.lineAt(tempo, kTicksPerBeat + 40.0) == std::optional<Tick>(kTicksPerBeat));
    CHECK_FALSE(g.lineAt(tempo, kTicksPerBeat * 1.5).has_value());
    editor.grid = 0;                                        // as fine as can be seen
    g.update(editor, 1.0);
    const Tick fine = g.step();
    g.update(editor, 0.02);
    CHECK(g.step() > fine);
    int lines = 0;
    g.update(editor, 0.00001);
    g.visitLines(tempo, 0.0, 1.0e8, [&](Tick, SongGrid::Line) { ++lines; });
    CHECK(lines < 200);
}

TEST_CASE("weak attacks count only when asked for") {
    const AudioData audio = hits();
    std::vector<double> onsets;
    for (int i = 0; i < 16; ++i) onsets.push_back(i * 0.5);
    const auto all = weighTransients(audio, onsets);
    REQUIRE(all.size() == 16);
    CHECK(all[2].strength > all[3].strength + 0.1f);
    CHECK(chooseCuts(all, 1.0, 0.0, 8.0).size() == 15);     // the start of the clip is no cut
    CHECK(chooseCuts(all, 0.1, 0.0, 8.0).size() == 7);
    CHECK(chooseCuts(all, 1.0, 1.9, 3.1).size() == 3);
    CHECK(chooseCuts({}, 1.0, 0.0, 8.0).empty());
}

TEST_CASE("cutting a clip keeps all of it") {
    Song s;
    const Tick start = s.now().start, end = s.now().end();
    const auto pieces = cutClip(s.p, s.clip, {3 * kBar, 2 * kBar, 2 * kBar, 0, end + 5});
    REQUIRE(pieces);
    REQUIRE(pieces->size() == 3);
    CHECK((*pieces)[0] == s.clip);
    CHECK(s.p.findClip((*pieces)[0])->start == start);
    CHECK(s.p.findClip((*pieces)[1])->start == 2 * kBar);
    CHECK(s.p.findClip((*pieces)[1])->audio.offsetSeconds == Approx(2.0));
    CHECK(s.p.findClip((*pieces)[2])->end() == end);

    Song t;
    const auto middle = cutOut(t.p, t.clip, 2 * kBar, 3 * kBar);
    REQUIRE(middle);
    CHECK(t.p.findClip(*middle)->start == 2 * kBar);
    CHECK(t.p.findClip(*middle)->length == kBar);
    CHECK(t.p.findTrack(t.track)->clips.size() == 3);
    CHECK_FALSE(cutOut(t.p, t.clip, 40 * kBar, 41 * kBar));
    Song whole;
    CHECK(*cutOut(whole.p, whole.clip, 0, 90 * kBar) == whole.clip);
}

TEST_CASE("slices land on the keys of a sampler and play what the clip played") {
    Song s;
    edit::ClipChanges changes;
    changes.gainDb = -3.0;
    changes.semitones = 2.5;
    const bool reversed = GENERATE(false, true);
    changes.reversed = reversed;
    REQUIRE(edit::setClips(s.p, {s.clip}, changes));
    const auto made = sliceToSampler(s.p, s.clip, {2.0, 6.0, 4.0, 99.0}, "Loop slices");
    REQUIRE(made);
    CHECK(made->pieces == 4);
    CHECK(s.now().muted);
    const Track& track = *s.p.findTrack(made->track);
    CHECK(track.name == "Loop slices");
    CHECK(s.p.trackIndex(made->track) == s.p.trackIndex(s.track) + 1);
    REQUIRE(track.devices.size() == 1);
    const Device& sampler = *track.devices[0];
    CHECK(sampler.type == "sampler");
    CHECK((*sampler.state)["slices"].size() == 4);
    CHECK((*sampler.state)["slices"][1].get<double>() == Approx(0.25));
    CHECK((*sampler.state)["reverse"].get<bool>() == reversed);
    const auto& notes = s.p.findClip(made->clip)->midi->notes;
    REQUIRE(notes.size() == 4);
    for (int i = 0; i < 4; ++i) {
        CHECK(notes[static_cast<std::size_t>(i)].start == i * kBar);
        CHECK(notes[static_cast<std::size_t>(i)].pitch == (reversed ? 39 - i : 36 + i));
    }
    const TrackId drums = *edit::addTrack(s.p, edit::NewTrack{});
    const ClipId midi = *edit::addMidiClip(s.p, drums, 0, kBar);
    CHECK_FALSE(sliceToSampler(s.p, midi, {1.0}, "x"));
}
