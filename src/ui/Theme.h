#pragma once
// Colours and shapes of the interface. Views never use literal colours: they take them from the
// theme, so a theme switch changes everything. Themes are JSON files in assets/themes/.
#include "core/Json.h"
#include "gfx/Geometry.h"

#include <array>
#include <string>
#include <vector>

namespace bitlody::ui {

using gfx::Color;

// Colours derived from one of the 16 palette colours, for tracks and clips.
struct TrackColors {
    Color base;            // the palette colour: colour bar, icons, meters
    Color clipHeader;      // title strip of a clip
    Color clipTitle;       // text on clipHeader
    Color clipTop, clipBottom;   // body gradient
    Color clipBorder;
    Color note;            // notes and waveforms on the body
    Color noteDim;         // notes of muted or inactive clips
    Color laneTint;        // very faint tint for the track's lane
};

struct Theme {
    std::string id, name, nameZh;
    bool dark = true;

    // Surfaces, from far to near
    Color window;          // behind all panels
    Color panel;           // panel body
    Color panelHeader;     // title strip of a panel, tab bar
    Color inset;           // sunken: text fields, lists, timeline background
    Color raised, raisedHover, raisedPressed;   // buttons
    Color popup;           // menus, tooltips, dialogs
    Color overlay;         // laid over the window behind a dialog (translucent)

    // Lines
    Color line;            // outlines
    Color lineSoft;        // separators inside a panel
    Color highlight;       // lit upper edge of raised things
    Color shade;           // lower edge
    Color shadow;          // drop shadow of popups (translucent)

    // Text
    Color text, textDim, textFaint;
    Color textOnAccent;    // on accent, play, record, ai and other bright fills

    // Meaning
    Color accent;          // selection, active tool, focus
    Color accentSoft;      // fill behind selected rows (translucent or dark)
    Color play;            // transport and playhead
    Color record;
    Color mute, solo;
    Color ai;              // everything an AI did or proposes
    Color aiSoft;
    Color good, warn, danger;

    // Displays
    Color lcd, lcdText, lcdDim;
    Color meterLow, meterMid, meterHigh, meterOff;

    // Timeline and piano roll
    Color gridBar, gridBeat, gridSub;
    Color laneA, laneB;                    // alternating bars or lanes
    Color rowWhite, rowBlack, rowRoot;     // piano roll rows for white keys, black keys, root of the scale
    Color rowOutside;                      // rows outside the scale
    Color keyWhite, keyBlack, keyText, keyDown;
    Color playhead;
    Color loop;                            // loop range in the ruler

    std::array<Color, 16> palette{};       // track colours as in Project
    std::array<TrackColors, 16> tracks{};  // derived in finish(), single fields can be overridden in the file

    // Shape, in units
    float controlRadius = 4.0f;            // buttons, fields, steps
    float panelRadius = 6.0f;
    float clipRadius = 4.0f;
    float noteRadius = 2.5f;
    float popupRadius = 8.0f;
    float glow = 0.6f;                     // strength of additive light effects, 0 = none

    const TrackColors& track(int index) const noexcept { return tracks[static_cast<std::size_t>(index < 0 ? 0 : index & 15)]; }
    void finish();                         // computes `tracks`
    static Theme fromJson(const Json& json, std::string* error = nullptr);
};

// All themes embedded in the program, in display order.
const std::vector<Theme>& allThemes();
const Theme& findTheme(const std::string& id);     // falls back to the first one

}  // namespace bitlody::ui
