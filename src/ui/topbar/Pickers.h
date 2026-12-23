#pragma once
// The popups below the values and buttons of the top bar: meter, key, and the settings of the metronome.
#include "ui/View.h"
#include "ui/topbar/SongState.h"

#include <array>

namespace bitlody::ui::topbar {

inline constexpr std::array<const char*, 8> kUsualMeters{"4/4", "3/4", "2/4", "5/4", "6/8", "7/8", "9/8", "12/8"};

void showMeterPicker(UiContext& ui, SongState& state, View& owner, RectF anchor);

// Changes the song while it is open, so that the piano roll shows the scale at once. All of it is one undo step.
void showKeyPicker(UiContext& ui, View& owner, RectF anchor);

// Volume, count-in, and whether it always clicks while recording (kClickWhileRecording).
void showMetronomeOptions(UiContext& ui, View& owner, RectF anchor);
inline constexpr const char* kClickWhileRecording = "transport.click_while_recording";       // a setting, off by default

}  // namespace bitlody::ui::topbar
