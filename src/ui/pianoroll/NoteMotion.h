#pragma once
// What moves in the picture of the notes although the song has already changed: notes glide to where they were
// quantised to, new ones assemble, deleted ones break apart, and what sounds or was just touched lights up.
//
// Everything here is decoration. Without an animation in progress look() costs one comparison.
#include "core/Diff.h"
#include "core/Model.h"
#include "ui/Anim.h"

#include <cstdint>
#include <vector>

namespace bitlody::ui::roll {

class NoteMotion {
public:
    struct Look {
        double start = 0.0, length = 0.0;       // ticks still to go, to be added
        float pitch = 0.0f;                     // semitones, the same
        float born = 1.0f;                      // below 1 while it assembles
        float flash = 0.0f;                     // just drawn or put down
        float hit = 0.0f;                       // just heard
        float mark = 0.0f;                      // changed by undo or redo
        float ai = 0.0f;                        // an AI has just changed it; the light runs round once
        bool unseen = false;                    // changed by an AI, not looked at yet
    };
    Look look(NoteId id, int pass) const noexcept;
    bool idle() const noexcept { return items_.empty() && !glides_; }

    struct Dying {
        Note note;
        std::uint32_t seed;                     // one layout and flight path per deletion
        Progress progress{0.40f, false};
    };
    const std::vector<Dying>& dying() const noexcept { return dying_; }

    // ---- What happened
    void change(const NoteChanges& changes, bool history, bool ai);
    void flash(NoteId id);
    void hit(NoteId id, int pass);
    void born(NoteId id);
    void die(const Note& note);
    void glide(NoteId id, double start, float pitch, double length);    // is on its way from there (relative to where it belongs)
    void seen(NoteId id);                       // the user has looked at it
    void clear();                               // another clip
    bool hasUnseen() const noexcept { return unseen_ > 0; }

    bool step(double dt, bool reducedMotion);   // true while something moves

private:
    struct Item {
        NoteId id;
        int pass = 0;                           // of the hit
        double start = 0.0, length = 0.0;
        float pitch = 0.0f;
        Progress born{0.16f}, ai{0.6f};
        Flash flash{0.08f}, hit{0.18f}, mark{0.24f};
        bool unseen = false;
        bool still() const noexcept { return start == 0.0 && length == 0.0 && pitch == 0.0f && born.done() && ai.done() && flash.value() == 0.0f && hit.value() == 0.0f && mark.value() == 0.0f && !unseen; }
    };
    Item& item(NoteId id);
    const Item* find(NoteId id) const noexcept;
    void makeRoom(const NoteChanges& changes);  // items for all of them at once
    void rebase();

    std::vector<Item> items_;                   // sorted by id
    std::vector<Dying> dying_;
    Spring rest_{0.0f, 0.16f, 0.9f};            // 1 -> 0: how much of every glide is still to go
    bool glides_ = false;
    int unseen_ = 0;
};

}  // namespace bitlody::ui::roll
