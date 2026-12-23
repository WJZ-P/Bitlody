#pragma once
// The tools of the audio editor: hear the clip alone, choose another clip of the track, what is on screen. In the main
// window they stand in the tab bar of the dock.
#include "ui/View.h"
#include "ui/audioclip/AudioModel.h"
#include "ui/controls/Button.h"
#include "ui/controls/Choice.h"
#include "ui/controls/Value.h"

#include <functional>
#include <vector>

namespace bitlody::ui::audioclip {

class AudioTools final : public View {
public:
    AudioTools(UiContext& context, AudioModel& model);

    std::function<void()> onZoomClip, onZoomAll, onSplit;

    void refresh();                                             // after the song or the clip has changed
    void tick(double dt) override;
    void resized() override;
    std::string hintText() override { return {}; }

private:
    std::vector<MenuItem> clipItems();

    AudioModel& model_;
    IconButton listen_;
    Dropdown clip_;
    IconButton split_, fit_, all_;
    Slider zoom_;
};

}  // namespace bitlody::ui::audioclip
