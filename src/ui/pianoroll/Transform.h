#pragma once
// Changes with settings, such as quantising or strumming: a small panel whose sliders show their effect on the notes
// at once. Applying it is one undo step; Esc and the cancel button put everything back.
#include "devices/Param.h"
#include "ui/View.h"
#include "ui/controls/Control.h"
#include "ui/pianoroll/Roll.h"

#include <functional>
#include <string>
#include <vector>

namespace bitlody::ui::roll {

struct Transform {
    std::string id;                             // the settings remember the values as "roll.<id>.<parameter>"
    Caption title;
    std::string icon;
    std::vector<ParamSpec> params;
    // Changes these notes of the clip. `values` in the order of `params`.
    std::function<void(MidiContent& notes, const std::vector<NoteId>& which, const std::vector<double>& values, const Roll& roll)> run;
};

const Transform& quantizeTransform();
const Transform& strumTransform();
const Transform& humanizeTransform();
const Transform& chopTransform();
const Transform& velocityTransform();
const Transform& rampTransform();

// Opens the panel next to `anchor` in `owner`. Works on the selected notes, or on all of the clip.
void openTransform(Roll& roll, const Transform& transform, View& owner, RectF anchor);

}  // namespace bitlody::ui::roll
