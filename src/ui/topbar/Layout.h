#pragma once
// Which parts of the top bar fit into the window, and where. Pure geometry, so that every width can be tested.
//
// From left to right: the logo, menus with the hint line below, transport, display, the lamps for solo and
// mute, scope, master; at the right end export and the switches for the panels. In a narrow window parts go
// one after the other, the least important first: what can also be reached through a menu, a key or the panel
// itself. Nothing moves to another place, so that the hand finds everything where it always is.
#include <juce_graphics/juce_graphics.h>

#include <array>
#include <cstddef>

namespace bitlody::ui::topbar {

enum class Part {
    logo, menus, undo, redo, history, hint,
    stop, play, record, loop, metronome, follow, typing,
    display, soloLamp, muteLamp, sound, master,
    exporter, browser, dock, mixer, ai,
    count
};
inline constexpr std::size_t kParts = static_cast<std::size_t>(Part::count);

// Widths that depend on the language.
struct Measures {
    int menuText = 150, menuTitles = 6;                      // all titles together, without the space between them
    int exportText = 74;                                     // the button with its text
};

struct Layout {
    std::array<juce::Rectangle<int>, kParts> places{};       // empty: no room
    int menuGap = 15;
    bool exportText = true;                                  // otherwise only the icon
    // ---- Inside the display. A width of 0: no room
    bool secondPosition = true;                              // bars and time side by side
    int positionWidth = 82, clockWidth = 84, tempoWidth = 82, meterWidth = 54, keyWidth = 64;

    const juce::Rectangle<int>& operator[](Part part) const noexcept { return places[static_cast<std::size_t>(part)]; }
    bool has(Part part) const noexcept { return !(*this)[part].isEmpty(); }
};

Layout layOut(int width, int height, const Measures& measures);

}  // namespace bitlody::ui::topbar
