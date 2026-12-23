#pragma once
// Numbers of the mixer that need no view: the scale that faders and meters share, how levels and pan positions
// are written, and what people may type for them.
#include <optional>
#include <string>

namespace bitlody::ui::mixer {

inline constexpr double kTopDb = 12.0;           // upper end of the faders
inline constexpr double kMeterTopDb = 6.0;       // upper end of the meters; above it there is room for the clip light
inline constexpr double kFirstLevel = -60.0;     // where the keys and the wheel leave silence: nobody hears less in a mix

// Place of a level on the way of a fader: 0 at the bottom, 0.708 at 0 dB, 1 at +12 dB. The meters use the same scale,
// so that a fader and the level beside it can be compared.
float placeOfDb(double db) noexcept;
float decibels(float gain) noexcept;             // of a linear level; kSilenceDb for silence

// "-3.2", "+2.0", "-inf"; with the unit "-3.2 dB".
std::string levelText(double db, bool withUnit);
// "C", "L23", "R100"; `pan` is -1..1.
std::string panText(double pan);

// What was typed: "-6", "-6 dB", "-inf", and "+=2" or "-=1.5" from where it is `now`. Nothing when it cannot be read.
std::optional<double> parseLevel(const std::string& text, double now);
// "C", "L23", "23R", "-23" (left), "0", "+=10".
std::optional<double> parsePan(const std::string& text, double now);

// Lets a position rest at a mark: within `rest` units around it the mark wins, and a little further on the position
// has caught up again. So the thing that is dragged never strays more than `rest` units from the pointer, and every
// value can still be reached.
float restingAt(float position, float mark, float rest) noexcept;

}  // namespace bitlody::ui::mixer
