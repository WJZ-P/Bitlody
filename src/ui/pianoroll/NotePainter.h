#pragma once
// Draws the notes: those of the clip in all their states, faint ones of the other tracks, and what an AI proposes.
#include "core/Diff.h"
#include "ui/View.h"
#include "ui/pianoroll/Roll.h"

#include <bitset>
#include <optional>
#include <vector>

namespace bitlody::ui::roll {

class NotePainter {
public:
    explicit NotePainter(Roll& roll) : roll_(roll) {}

    void songChanged();                                         // after every change of the song, the clip or the proposal
    void tick(double dt);

    // In this order. r: the note area.
    void rows(Canvas& c, RectF r) const;
    void otherTracks(Canvas& c, RectF r) const;
    void notes(Canvas& c, RectF r) const;
    void proposal(Canvas& c, RectF r) const;

    RectF areaOf(const Shown& note) const noexcept;             // where it belongs
    RectF areaOf(Tick songStart, Tick length, int pitch) const noexcept;
    // One note in the look of the clip; for the note under a pencil, and for what is played while recording.
    void single(Canvas& c, RectF r, int pitch, int velocity, Color base) const;

    std::bitset<128> sounding(double tick) const;               // keys the clip holds down at this moment
    struct Other { TrackId track; ClipId clip; NoteId note; };
    const Roll::Part* participantAt(double tick, int pitch, NoteId* note = nullptr) const;
    std::optional<Other> otherAt(double tick, int pitch) const; // the note of another clip there
    bool hasProposal() const noexcept { return proposed_ != nullptr; }
    const NoteChanges* proposed() const noexcept { return proposed_; }
    void crumbleProposal(const NoteChanges& gone, View& area) const;    // it was turned down

private:
    struct Style { bool selected = false, hovered = false, muted = false, heard = true, playing = false, doomed = false; };
    void note(Canvas& c, const Note& n, RectF r, const Style& style, const NoteMotion::Look& look) const;
    void label(Canvas& c, RectF r, int pitch, Color fill) const;
    template <class Fn> void visitOthers(double from, double to, Fn&& fn) const;

    Roll& roll_;
    std::vector<const Track*> others_;                          // tracks whose notes show through
    const NoteChanges* proposed_ = nullptr;
    std::vector<NoteId> doomed_;                                // notes the proposal removes or moves
    Progress ghosts_{0.18f};                                    // the proposal assembles
};

}  // namespace bitlody::ui::roll
