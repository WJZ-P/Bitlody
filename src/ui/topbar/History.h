#pragma once
// The history of the song as a popup: every step with who did it, a person or an AI, and when. A click goes back
// to the state right after that step, or forward again; the steps in between stay until the next edit.
#include "ui/View.h"

#include <string>

namespace bitlody::ui::topbar {

void showHistory(UiContext& ui, View& owner, RectF anchor);

// "Move clip" for the step that undo takes back next, or redo brings back. Empty when there is none.
std::string undoLabel(UiContext& ui);
std::string redoLabel(UiContext& ui);

// "just now", "3 min ago", "14:05", "12-22 14:05". Both in seconds since 1970.
std::string whenText(const UiContext& ui, double time, double now);

}  // namespace bitlody::ui::topbar
