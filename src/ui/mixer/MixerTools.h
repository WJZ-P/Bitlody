#pragma once
// The tools of the mixer for the right end of the tab bar: how wide the strips are and what they show, all mutes and
// solos off, and all peaks back to zero.
#include "ui/controls/Button.h"
#include "ui/controls/Choice.h"

#include <vector>

namespace bitlody::ui::mixer {

class MixerPanel;

class MixerTools final : public View {
public:
    MixerTools(UiContext& context, MixerPanel& mixer);

    void tick(double dt) override;
    void resized() override;
    void draw(Canvas& c) override;

private:
    void showState();
    MixerPanel& mixer_;
    TogglePill mute_, solo_;
    IconButton peaks_, devices_, sends_, pan_, analysis_;
    Dropdown width_;
    std::vector<float> lines_;                   // where separators are
};

}  // namespace bitlody::ui::mixer
