#pragma once
// What the thing under the pointer is and what can be done with it, in one line: "Volume -3.0 dB · Drag to change ·
// Double-click resets". The first part is brighter; parts that have no room are left out as a whole. The place for
// hints is the line below the menus; here they appear only when that line has to cut them (UiContext::hintCut).
#include "ui/View.h"

#include <string>

namespace bitlody::ui::statusbar {

class HintText final : public View {
public:
    explicit HintText(UiContext& context);
    void draw(Canvas& c) override;
    void tick(double dt) override;
    bool isUp() const noexcept { return there_.target() > 0.0f; }

private:
    std::string shown_;
    Spring there_{0.0f, 0.10f};             // fades out when there is nothing to say
};

}  // namespace bitlody::ui::statusbar
