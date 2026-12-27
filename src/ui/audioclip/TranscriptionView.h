#pragma once
// Preview just the selected range, edit the candidates and explicitly write a new track.
#include "ui/View.h"

namespace bitlody::ui::audioclip {

void previewNotes(View& owner, ClipId clip, Tick first, Tick last, bool pianoModel);

}  // namespace bitlody::ui::audioclip
