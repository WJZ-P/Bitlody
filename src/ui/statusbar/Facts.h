#pragma once
// The song and the selection in a few words, for the left end of the status bar.
#include "api/EditorState.h"
#include "core/Model.h"
#include "ui/UiContext.h"

#include <string>

namespace bitlody::ui::statusbar {

std::string songFacts(const UiContext& ui, const Project& song);        // "8 tracks · 24 clips · 3:02"
std::string songDetails(const UiContext& ui, const Project& song);      // more of it, for the tooltip

// "12 notes selected · C3 - G4 · 2 bars". Of what is most specific: notes, clips, a range, several tracks. Empty when
// nothing of that is selected; a single track always is, so it does not count.
std::string selectionFacts(const UiContext& ui, const Project& song, const EditorState& editor);

}  // namespace bitlody::ui::statusbar
