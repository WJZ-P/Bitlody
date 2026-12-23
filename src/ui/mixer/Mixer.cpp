// The factory of the mixer; see MixerPanel.h.
#include "ui/Panels.h"
#include "ui/mixer/MixerPanel.h"

namespace bitlody::ui {

std::unique_ptr<View> createMixer(UiContext& context) { return std::make_unique<mixer::MixerPanel>(context); }

}  // namespace bitlody::ui
