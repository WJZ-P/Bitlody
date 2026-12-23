#pragma once
// Reads the values that people and AIs write in commands, and writes them the same way: positions
// ("9:3.5"), lengths ("2 bars"), ranges ("9-16"), and numbers with units ("-6dB", "800Hz", "30R").
//
//     const BarTime time(project);
//     const auto at = time.position(args["at"], "at");          // Result<Tick>
//     if (!at) return at.error();                               // `at: bar 9 has 4 beats, so "9:7" does not exist.`
//
// Rules: a unit in the text always counts. A bare number is taken in the unit of the parameter; when it
// looks like a mix-up (0.8 for a level in dB) it still works, but adds a warning. Values beyond the range
// are limited and reported. What cannot be understood is an error that shows how to write it.
#include "core/Json.h"
#include "core/Result.h"
#include "core/TempoMap.h"
#include "devices/Param.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bitlody::cmd {

// --------------------------------------------------------------------------------------- warnings
// Things that worked but deserve attention. The most serious ones come first, and there are never more
// than five, because a long list is not read.
class Warnings {
public:
    enum class Level { hint, normal, serious };
    void add(std::string text, Level level = Level::normal);
    std::vector<std::string> take();
    bool empty() const noexcept { return items_.empty(); }

private:
    struct Item { Level level; std::string text; };
    std::vector<Item> items_;
};

// ------------------------------------------------------------------------------------------- time
struct Span {
    Tick start = 0, end = 0;
    Tick length() const noexcept { return end - start; }
    bool empty() const noexcept { return end <= start; }
    bool contains(Tick t) const noexcept { return t >= start && t < end; }
    bool overlaps(Tick from, Tick to) const noexcept { return from < end && to > start; }
};

// Bars and beats of one state of the song; make a new one after changing meters. Bars and beats count
// from 1. A beat is what the lower number of the meter says (an eighth note in 6/8), as musicians count.
class BarTime {
public:
    explicit BarTime(const Project& project);

    // "9:3.5", "9" or 9 (start of bar 9), "9.3.2" (as the time display writes it), "start", "end".
    Result<Tick> position(const Json& value, const std::string& name) const;
    // Beats (quarter notes) as a number or text, "2 bars", "1.5 beats", "1/16", "1/8t", "10 ms". Always > 0.
    Result<Tick> length(const Json& value, Tick at, const std::string& name) const;
    // A distance in either direction: the same with an optional sign, "-1 bar".
    Result<Tick> shift(const Json& value, Tick at, const std::string& name) const;
    // "9-16" (both bars included), "9" (one bar), "9:3-10:2" (up to the second position), "9-end", "all", or the
    // name of a section ("chorus").
    Result<Span> range(const Json& value, const std::string& name) const;

    std::string text(Tick position) const;                  // "9:3.5"
    std::string text(const Span& range) const;              // "bars 9-16", "bar 9", "9:3-10:2"
    std::string shortText(const Span& range) const;         // the same without the word: "9-16"
    std::string lengthText(Tick length, Tick at) const;     // "4 bars", "1.5 beats"

    const TempoMap& map() const noexcept { return map_; }
    Tick songEnd() const noexcept { return songEnd_; }
    Span barAt(Tick position) const;                        // the bar around a position
    Span wholeBars(const Span& range) const;                // widened to bar lines
    Tick plusBars(Tick at, double bars) const;
    Tick secondsAfter(Tick at, double seconds) const;       // how many ticks pass in that time

private:
    Result<Tick> point(std::string_view text, const std::string& name, const std::string& original, bool asEnd) const;
    TempoMap map_;
    Tick songEnd_ = 0;
    struct Section { std::string name; Span span; };
    std::vector<Section> sections_;
};

// Step lengths: "1/16", "1/8t", 16.
struct Grid {
    Tick step = kTicks16th;                                 // straight length
    bool triplets = false;                                  // three steps in the time of two
    Tick ticks() const noexcept { return triplets ? step * 2 / 3 : step; }
};
Result<Grid> readGrid(const Json& value, const std::string& name);
std::string gridText(const Grid& grid);
std::string gridText(Tick step);                            // "1/16", or "0.75 beats" when it is no plain note value

// ----------------------------------------------------------------------------------------- values
// A value for a parameter in its plain unit. `current` is mentioned when the value cannot be read.
Result<double> readValue(const Json& value, const ParamSpec& spec, const std::string& name, Warnings& warnings, std::optional<double> current = {});
// "20L", "C", "35R", "-20%", -0.2
Result<double> readPan(const Json& value, const std::string& name, Warnings& warnings);
// "70%", 70 or 0.7 -> 0.7. Numbers up to 1 are taken as they are, larger ones as percent.
Result<double> readShare(const Json& value, const std::string& name, double max = 1.0);
// "A minor", "F# dorian", "Bb", "Cm"
Result<Key> readKey(const std::string& text, const std::string& name);
// "3/4", "7/8"
Result<Meter> readMeter(const std::string& text, const std::string& name);
// "Em7", "C4", 60 -> the pitch 0..127
Result<int> readPitch(const Json& value, const std::string& name);

std::string levelText(double db);                           // "-6.0 dB", "-inf dB"
std::string panText(double pan);                            // "C", "20L", "35R"
std::string keyText(const Key& key);                        // "A minor"
std::string meterText(const Meter& meter);                  // "4/4"
std::string numberText(double value, int maxDecimals = 3);  // 1.5, 12, 0.333: no trailing zeros
std::string clockText(double seconds);                      // "2:26"
bool prefersFlats(const Key& key) noexcept;                 // spell with b instead of #

// -------------------------------------------------------------------------------------- plain text
// Reads a number from the front of `text` and removes it. Independent of the locale, which plug-ins may change.
std::optional<double> takeNumber(std::string_view& text);
std::string_view trimmed(std::string_view text) noexcept;
std::string lowerCase(std::string_view text);               // ASCII letters only
std::string joined(const std::vector<std::string>& parts, const std::string& separator = ", ");
std::string plural(std::int64_t count, const std::string& noun);   // "1 note", "3 notes", "1,024 notes"
std::string withCommas(std::int64_t number);
std::string shortened(const std::string& text, std::size_t bytes);  // "..." marks what is missing; never cuts a character in half
// How different two words are, ignoring case: 0 = the same.
int textDistance(std::string_view a, std::string_view b);

}  // namespace bitlody::cmd
