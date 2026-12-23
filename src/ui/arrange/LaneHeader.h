#pragma once
// The header of an automation lane: which parameter it moves, what the value is at the playhead, and switches to turn
// it off, hide it or add another one.
#include "ui/arrange/Headers.h"
#include "ui/arrange/Lanes.h"
#include "ui/controls/Button.h"

#include <cstdint>
#include <string>

namespace bitlody::ui::arrange {

class LaneHeader final : public RowHeader {
public:
    LaneHeader(UiContext& context, HeaderList& list, Stage& stage, const Row& row);

    void follow(const Row& row) override;
    void doubleClickedAt(float x, float y) override;
    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override { layOut(); }
    std::string hintText() override;

private:
    const AutomationLane* lane() const noexcept;
    void layOut();
    void updateValue(const Track& track, const AutomationLane& lane, const LaneInfo& info);
    Json target() const;                            // as the commands want it

    LedDot on_;
    Button param_;
    IconButton hide_, add_;
    Spring hover_{0.0f, 0.09f};
    int color_ = -1;
    RectF valueArea_, detailArea_;
    std::string name_, detail_, value_;
    double shownAt_ = -1.0;                         // what `value_` belongs to
    std::uint64_t version_ = 0;
};

}  // namespace bitlody::ui::arrange
