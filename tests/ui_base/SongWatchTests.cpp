#include "ui/SongWatch.h"
#include "ui/UiContext.h"

#include <juce_events/juce_events.h>

#include <catch_amalgamated.hpp>

using namespace bitlody;

namespace {

struct Rig {
    juce::ScopedJuceInitialiser_GUI init;
    Session session{[] { SessionOptions o; o.openAudioDevice = false; o.startServer = false; return o; }()};
    gfx::Resources resources;
    ui::UiContext ui{session, resources};
    ui::SongWatch& watch = *ui.watch;
    Document& doc = session.document();
    TrackId lead, bass;
    ClipId clip;

    Rig() {
        ui.now = 10.0;
        REQUIRE(doc.edit({"Set up"}, [&](Project& p) -> Result<void> {
            for (TrackId* id : {&lead, &bass}) {
                Track t;
                t.id = *id = p.makeId<TrackId>();
                p.tracks.emplace_back(std::move(t));
            }
            Clip c;
            c.id = clip = p.makeId<ClipId>();
            c.length = kTicksPerBeat * 4;
            p.editTrack(lead)->clips.emplace_back(std::move(c));
            return {};
        }));
    }
    static NoteId addNote(Document& d, ClipId clip, int pitch, const Actor& actor) {
        NoteId id;
        REQUIRE(d.edit({"Add note", actor}, [&](Project& p) -> Result<void> {
            Note n;
            n.id = id = p.makeId<NoteId>();
            n.pitch = static_cast<std::uint8_t>(pitch);
            n.length = kTicksPerBeat;
            p.editMidi(clip, [&](MidiContent& m) { m.notes.push_back(n); });
            return {};
        }));
        return id;
    }
};

}  // namespace

TEST_CASE("what an AI touches glows for a moment, what the user does never") {
    Rig r;
    const auto mine = Rig::addNote(r.doc, r.clip, 60, Actor::user());
    CHECK(r.watch.aiGlow(mine) == 0.0f);
    CHECK(r.watch.aiGlow(r.clip) == 0.0f);

    const auto theirs = Rig::addNote(r.doc, r.clip, 64, Actor::ai("Claude"));
    CHECK(r.watch.aiGlow(theirs) == 1.0f);
    CHECK(r.watch.aiGlow(r.clip) == 1.0f);
    CHECK(r.watch.aiGlow(r.lead) == 1.0f);       // the track that has the clip
    CHECK(r.watch.aiGlow(r.bass) == 0.0f);
    CHECK(r.watch.aiGlow(mine) == 0.0f);

    r.ui.frameRequested = false;
    r.ui.now += ui::SongWatch::kGlowSeconds * 0.5;
    const float half = r.watch.aiGlow(theirs);
    CHECK((half > 0.2f && half < 0.8f));
    CHECK(r.ui.frameRequested);                  // keeps the picture moving while it fades
    r.ui.frameRequested = false;
    r.ui.now += ui::SongWatch::kGlowSeconds;
    CHECK(r.watch.aiGlow(theirs) == 0.0f);
    CHECK_FALSE(r.ui.frameRequested);
}

TEST_CASE("changes arrive with their difference, another song without one") {
    Rig r;
    int edits = 0, loads = 0;
    std::vector<ClipId> gone;
    const auto c = r.watch.songChanged.connect([&](const DocumentChange&, const ProjectDiff* diff) {
        if (!diff) { ++loads; return; }
        ++edits;
        gone.insert(gone.end(), diff->clipsRemoved.begin(), diff->clipsRemoved.end());
    });
    REQUIRE(r.doc.edit({"Remove"}, [&](Project& p) -> Result<void> { p.editTrack(r.lead)->clips.clear(); return {}; }));
    CHECK(edits == 1);
    CHECK(gone == std::vector<ClipId>{r.clip});
    r.doc.undo();
    CHECK(edits == 2);
    r.doc.load(Project::createEmpty());
    CHECK(loads == 1);
}

TEST_CASE("a proposal is shown as the song would be, also after the user went on working") {
    Rig r;
    CHECK(r.watch.proposal() == nullptr);
    CHECK(r.watch.proposed() == nullptr);
    CHECK(r.watch.proposalDiff().empty());
    int told = 0;
    const auto c = r.watch.proposalChanged.connect([&] { ++told; });

    auto& p = r.session.proposals().begin("A melody", Actor::ai("Claude"));
    const auto note = Rig::addNote(*p.doc, r.clip, 72, Actor::ai("Claude"));
    r.session.proposals().touched(p);
    CHECK(told == 2);
    REQUIRE(r.watch.proposed() != nullptr);
    REQUIRE(r.watch.proposedNotes(r.clip) != nullptr);
    CHECK(r.watch.proposedNotes(r.clip)->added.size() == 1);
    CHECK(r.watch.isProposed(note));
    CHECK(r.watch.isProposed(r.clip));
    CHECK_FALSE(r.watch.isProposed(r.bass));

    // The user turns a fader meanwhile: that is part of the picture, but not of the difference.
    REQUIRE(r.doc.edit({"Volume"}, [&](Project& q) -> Result<void> { q.editTrack(r.bass)->volumeDb = -9; return {}; }));
    CHECK(r.watch.proposed()->findTrack(r.bass)->volumeDb == -9);
    CHECK_FALSE(r.watch.isProposed(r.bass));

    REQUIRE(r.session.proposals().accept(p.id));
    CHECK(r.watch.proposed() == nullptr);
    CHECK(r.watch.proposedNotes(r.clip) == nullptr);
    CHECK(r.watch.aiGlow(note) == 1.0f);         // accepted: now it is an edit made by the AI
}
