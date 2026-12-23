#include "ui/Panels.h"
#include "ui/arrange/ArrangementView.h"

#include <memory>

namespace bitlody::ui {

std::unique_ptr<View> createArrangement(UiContext& ui) { return std::make_unique<arrange::ArrangementView>(ui); }

}  // namespace bitlody::ui
