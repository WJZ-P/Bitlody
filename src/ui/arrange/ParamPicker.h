#pragma once
// A popup to choose what an automation lane controls: the mixer strip of a track, its sends and the parameters of its
// devices. Typing searches in both languages and by pinyin. What was moved last comes first;
// `current` is what the lane shows now.
#include "core/Model.h"
#include "ui/View.h"

#include <functional>
#include <optional>
#include <utility>

namespace bitlody::ui::arrange {

void showParamPicker(UiContext& ui, View& owner, RectF anchor, TrackId track, const std::optional<std::pair<TrackId, ParamRef>>& lastMoved, const std::optional<ParamRef>& current,
                     std::function<void(const ParamRef&)> choose);

}  // namespace bitlody::ui::arrange
