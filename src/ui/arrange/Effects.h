#pragma once
// Short-lived pictures that say what has just happened: new clips assemble from little squares, deleted ones
// crumble where they were, undo lets outlines flash, and what an AI has changed keeps a mark until somebody has
// looked at it. Only pictures: the song is always further already.
#include "core/Diff.h"
#include "core/Document.h"
#include "gfx/Geometry.h"
#include "ui/Anim.h"
#include "ui/UiContext.h"

#include <unordered_map>
#include <utility>
#include <vector>

namespace bitlody::ui::arrange {

// What to add to the picture of one clip.
struct ClipEffect {
    float missing = 0.0f;                   // 1: not there yet .. 0: complete
    float outline = 0.0f;                   // a light around it
    gfx::Color outlineColor;
    float hit = 0.0f;                       // the playhead has just reached it
    float gapLeft = 0.0f, gapRight = 0.0f;  // the halves of a split clip step back a little
    float dx = 0.0f, dy = 0.0f;             // still on the way from its old place
    bool marked = false;                    // changed by an AI and not seen yet
    float run = 1.0f;                       // a light that goes once around the edge of a marked clip, 1: arrived
};

class Effects {
public:
    explicit Effects(UiContext& ui) : ui_(ui) {}

    // After a change of the song. byHand: a gesture is making it, so the hand shows what happens.
    void songChanged(const DocumentChange& change, const ProjectDiff* diff, bool byHand);
    void clear();
    void tick(double dt);

    ClipEffect of(ClipId id) const;

    void flash(ClipId id, gfx::Color color);        // an outline that fades
    void hit(ClipId id);
    void split(ClipId left, ClipId right);
    void glide(ClipId id, float fromX, float fromY);        // it is somewhere else now and goes there from its old place, given relative to the new one
    void seen(ClipId id) { marks_.erase(id); }      // the user has looked at what the AI did
    bool isMarked(ClipId id) const { return marks_.count(id) > 0; }

    void snapped(Tick at);                          // something has just snapped to this position
    float snapFlash(Tick& at) const noexcept { at = snapAt_; return snap_; }

    // Clips that are gone. They fade where they were.
    struct Remains { Cow<Clip> clip; TrackId track; int color = 0; Progress gone{0.18f, false}; };
    const std::vector<Remains>& remains() const noexcept { return remains_; }

    // Dust for the particle view, collected until somebody knows where the clips are on the screen.
    struct Dust { ClipId clip; bool appears = false; TrackId track; Tick start = 0, length = 0; int color = 0; };
    std::vector<Dust> takeDust() { return std::exchange(dust_, {}); }

    // Clips that commands or others have moved: whoever knows the places on the screen lets them glide().
    struct Moved { ClipId clip; TrackId track; Tick start = 0; };           // where they were
    std::vector<Moved> takeMoved() { return std::exchange(moved_, {}); }

    // Undo and redo changed something that is not on show: arrows at the edge point there for a moment.
    struct Pointer { TrackId track; Tick from = 0, to = 0; gfx::Color color; };
    const std::vector<Pointer>& pointers() const noexcept { return pointers_; }
    float pointerLight() const noexcept { return pointerTime_; }

private:
    struct Light {
        Flash outline{0.24f}, hit{0.18f};
        gfx::Color color;
        Spring gapLeft{0.0f, 0.12f, 0.9f}, gapRight{0.0f, 0.12f, 0.9f}, dx{0.0f, 0.16f, 0.9f}, dy{0.0f, 0.16f, 0.9f};
        Progress appears{0.16f};
        bool step(double dt, bool still);
    };
    void mark(ClipId id);

    UiContext& ui_;
    std::unordered_map<ClipId, Light> lights_;
    std::unordered_map<ClipId, Progress> marks_;
    std::vector<Remains> remains_;
    std::vector<Dust> dust_;
    std::vector<Moved> moved_;
    std::vector<Pointer> pointers_;
    Progress pointerRun_{0.9f};
    float pointerTime_ = 0.0f;
    Tick snapAt_ = 0;
    Flash snap_{0.18f};
};

}  // namespace bitlody::ui::arrange
