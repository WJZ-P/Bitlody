#pragma once
// How the window is divided between the panels. Plain arithmetic without views, so that it can be tested alone.
//
//     top bar
//     browser | arrangement     | AI panel
//             | dock (editors)  |
//     status bar
#include "ui/Panels.h"

namespace bitlody::ui {

// What the user wants. Lengths in units.
struct PanelSizes {
    float browser = static_cast<float>(metrics::browserWidth), ai = static_cast<float>(metrics::aiPanelWidth);
    float dock = 0.0f;                              // 0: never dragged, about half of the height
    bool browserOpen = true, aiOpen = true, dockOpen = true;
    bool dockFull = false;                          // the editors take the place of the arrangement
};

// What fits.
struct WindowPlan {
    int browser = 0, ai = 0;                        // widths; 0: closed
    bool browserFloats = false, aiFloats = false;   // too little room: lies over the middle instead of beside it
    int dock = 0;                                   // height; closed, only its tabs are left
    bool dockCovers = false;                        // nothing of the arrangement is left
};

namespace limits {
inline constexpr float browserMin = 180, browserMax = 480;
inline constexpr float aiMin = 260, aiMax = 600;
inline constexpr float middleMin = 460;             // below this no editor is usable
inline constexpr float dockMin = 160, arrangementMin = 120;
inline constexpr float collapse = 120;              // dragged smaller than this a side panel closes
}  // namespace limits

WindowPlan planWindow(int width, int height, const PanelSizes& wanted);
// The height between the top bar and the status bar that arrangement and dock share.
int roomBetweenBars(int height) noexcept;

}  // namespace bitlody::ui
