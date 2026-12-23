#pragma once
// Description of a device parameter. Everything that shows, edits, automates or documents a
// parameter (knobs, automation lanes, MIDI mapping, the AI interface) works from this alone.
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bitlody {

struct ParamSpec {
    std::string id;                      // stable snake_case name, unique within the device
    std::string name, nameZh;            // short label for a knob
    double min = 0.0, max = 1.0, def = 0.0;
    // log: frequencies, times. square: fine control near min. fader: mixer taper in dB, silent at the bottom
    enum class Curve { linear, log, square, fader } curve = Curve::linear;
    std::string unit;                    // "Hz" "dB" "ms" "s" "%" "st" "ct" "x" or empty
    bool integer = false;
    std::vector<std::string> choices;    // non-empty: the value is an index into this list
    std::vector<std::string> choicesZh;  // same size as choices, or empty
    std::string group, groupZh;          // section of the panel, e.g. "Filter" / "滤波"
    std::string help;                    // one sentence for tooltips and for AIs

    bool isChoice() const noexcept { return !choices.empty(); }
    bool isToggle() const noexcept { return choices.size() == 2 && choices[0] == "off" && choices[1] == "on"; }

    double clamp(double v) const noexcept;
    double toNormal(double plain) const noexcept;       // plain -> 0..1
    double fromNormal(double normal) const noexcept;    // 0..1 -> plain, rounded for integers and choices
    std::string format(double plain, bool chinese = false) const;   // "1.20 kHz", "-6.0 dB", "锯齿"
    std::optional<double> parse(std::string_view text) const;       // accepts what format() prints, plain numbers and choice names

    // Shorthands for the tables in the device sources. Each returns the spec so that calls chain:
    //   ParamSpec::freq("cutoff", "Cutoff", "截止", 20, 20000, 8000).in("Filter", "滤波").tip("...")
    static ParamSpec linear(std::string id, std::string name, std::string zh, double min, double max, double def, std::string unit = {});
    static ParamSpec freq(std::string id, std::string name, std::string zh, double min, double max, double def);     // Hz, log
    static ParamSpec time(std::string id, std::string name, std::string zh, double minMs, double maxMs, double defMs); // ms, log (min must be > 0)
    static ParamSpec db(std::string id, std::string name, std::string zh, double min, double max, double def);
    static ParamSpec percent(std::string id, std::string name, std::string zh, double def, double min = 0, double max = 100);
    static ParamSpec whole(std::string id, std::string name, std::string zh, int min, int max, int def, std::string unit = {});
    static ParamSpec choice(std::string id, std::string name, std::string zh, std::vector<std::string> choices, int def, std::vector<std::string> choicesZh = {});
    static ParamSpec toggle(std::string id, std::string name, std::string zh, bool def);
    ParamSpec& in(std::string g, std::string gZh) & { group = std::move(g); groupZh = std::move(gZh); return *this; }
    ParamSpec&& in(std::string g, std::string gZh) && { group = std::move(g); groupZh = std::move(gZh); return std::move(*this); }
    ParamSpec&& tip(std::string text) && { help = std::move(text); return std::move(*this); }
};

// Parameters of a mixer strip as used by ParamRef without a device: "volume", "pan", "mute" and
// "send:<track id>". Null for anything else.
const ParamSpec* mixerParam(std::string_view param) noexcept;

}  // namespace bitlody
