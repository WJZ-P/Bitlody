#include "devices/chip/DrumState.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace bitlody {

const std::array<DrumPadInfo, kDrumPads>& drumPads() {
    static const std::array<DrumPadInfo, kDrumPads> pads = {{
        {"kick", 36, "Kick", "底鼓", DrumGroup::kick, 0.0, 0},
        {"snare", 38, "Snare", "军鼓", DrumGroup::snare, 0.0, 0},
        {"clap", 39, "Clap", "拍手", DrumGroup::snare, 0.08, 0},
        {"rim", 37, "Rim", "鼓边", DrumGroup::snare, -0.15, 0},
        {"closed_hat", 42, "Closed Hat", "闭合踩镲", DrumGroup::hats, 0.2, 1},
        {"open_hat", 46, "Open Hat", "开放踩镲", DrumGroup::hats, 0.2, 1},
        {"crash", 49, "Crash", "吊镲", DrumGroup::hats, -0.3, 0},
        {"ride", 51, "Ride", "叮叮镲", DrumGroup::hats, 0.35, 0},
        {"low_tom", 41, "Low Tom", "低音嗵鼓", DrumGroup::toms, 0.35, 0},
        {"mid_tom", 45, "Mid Tom", "中音嗵鼓", DrumGroup::toms, 0.0, 0},
        {"high_tom", 48, "High Tom", "高音嗵鼓", DrumGroup::toms, -0.35, 0},
        {"cowbell", 56, "Cowbell", "牛铃", DrumGroup::percussion, -0.2, 0},
        {"shaker", 70, "Shaker", "沙锤", DrumGroup::percussion, 0.4, 0},
        {"claves", 75, "Claves", "响棒", DrumGroup::percussion, -0.4, 0},
        {"perc1", 60, "Perc 1", "打击 1", DrumGroup::percussion, -0.25, 0},
        {"perc2", 61, "Perc 2", "打击 2", DrumGroup::percussion, 0.25, 0},
    }};
    return pads;
}

const std::vector<ParamSpec>& drumPadParams() {
    static const std::vector<ParamSpec> table = {
        ParamSpec::linear("tune", "Tune", "音高", -24, 24, 0, "st").tip("Pitch of the pad."),
        ParamSpec::percent("decay", "Decay", "衰减", 100, 10, 400).tip("Length of the sound; 100% is as the kit has it. Samples get shorter below 100%."),
        ParamSpec::percent("tone", "Tone", "音色", 50).tip("Darker below 50, brighter above. On samples a low-pass below 50 and a high-pass above."),
        ParamSpec::percent("punch", "Punch", "冲击", 50).tip("Strength of the attack: pitch drop and click."),
        ParamSpec::percent("noise", "Noise", "噪声", 50).tip("Amount of noise: snare wires, hat sizzle, dirt. No effect on samples."),
        ParamSpec::db("level", "Level", "电平", -48, 12, 0).tip("Volume of the pad."),
        ParamSpec::linear("pan", "Pan", "声像", -1, 1, 0).tip("Position from -1 (left) to 1 (right)."),
        ParamSpec::percent("velocity", "Velocity", "力度", 70).tip("How much soft hits lower the volume and darken the sound."),
        ParamSpec::whole("choke", "Choke", "互斥组", 0, 8, 0).tip("Pads of the same group cut each other off, like closed and open hat; 0 is no group."),
        ParamSpec::percent("start", "Start", "起点", 0).tip("Where the sample begins, in percent of the file."),
        ParamSpec::percent("end", "End", "终点", 100).tip("Where the sample ends, in percent of the file."),
    };
    return table;
}

namespace {

const ParamSpec& padParam(const char* id) {
    for (const auto& p : drumPadParams())
        if (p.id == id) return p;
    return drumPadParams().front();
}

// Pads are named by id or by their General MIDI note ("36").
int findPad(const std::string& key) {
    for (int i = 0; i < kDrumPads; ++i) {
        const auto& pad = drumPads()[static_cast<std::size_t>(i)];
        if (key == pad.id || key == std::to_string(pad.note)) return i;
    }
    return -1;
}

const Json* padObject(const Json& state) {
    if (!state.is_object()) return nullptr;
    const auto it = state.find("pads");
    return it != state.end() && it->is_object() ? &*it : nullptr;
}

double number(const Json& pad, const char* key, double standard) {
    const auto it = pad.find(key);
    return it != pad.end() && it->is_number() ? padParam(key).clamp(it->get<double>()) : standard;
}

void merge(DrumPadSettings& s, const Json& pad) {
    if (const auto it = pad.find("note"); it != pad.end() && it->is_number()) s.note = static_cast<int>(std::clamp(it->get<double>(), 0.0, 127.0));
    if (const auto it = pad.find("name"); it != pad.end() && it->is_string()) s.name = it->get<std::string>();
    if (const auto it = pad.find("sample"); it != pad.end() && it->is_string()) s.sample = it->get<std::string>();
    if (const auto it = pad.find("reverse"); it != pad.end() && it->is_boolean()) s.reverse = it->get<bool>();
    s.tune = number(pad, "tune", s.tune);
    s.decay = number(pad, "decay", s.decay);
    s.tone = number(pad, "tone", s.tone);
    s.punch = number(pad, "punch", s.punch);
    s.noise = number(pad, "noise", s.noise);
    s.level = number(pad, "level", s.level);
    s.pan = number(pad, "pan", s.pan);
    s.velocity = number(pad, "velocity", s.velocity);
    s.choke = static_cast<int>(number(pad, "choke", s.choke));
    s.start = number(pad, "start", s.start);
    s.end = number(pad, "end", s.end);
}

// Notes of General MIDI drum parts that have no pad of their own play the closest relative.
constexpr std::array<std::pair<int, int>, 30> kRelatives = {{
    {35, 36}, {40, 38}, {44, 42}, {43, 41}, {47, 45}, {50, 48}, {52, 49}, {55, 49}, {57, 49}, {53, 51}, {59, 51}, {80, 51}, {81, 51}, {54, 70}, {58, 70},
    {69, 70}, {73, 70}, {74, 70}, {82, 70}, {76, 75}, {77, 75}, {62, 60}, {63, 60}, {65, 60}, {78, 60}, {64, 61}, {66, 61}, {79, 61}, {67, 56}, {68, 56},
}};

}  // namespace

std::array<DrumPadSettings, kDrumPads> drumPadSettings(const Json& state) {
    std::array<DrumPadSettings, kDrumPads> out;
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i].note = drumPads()[i].note;
        out[i].pan = drumPads()[i].pan;
        out[i].choke = drumPads()[i].choke;
    }
    if (const Json* pads = padObject(state))
        for (auto it = pads->begin(); it != pads->end(); ++it)
            if (const int i = findPad(it.key()); i >= 0 && it->is_object()) merge(out[static_cast<std::size_t>(i)], *it);
    return out;
}

namespace chip {

DrumState parseDrumState(const Json& state, const DeviceHost& host) {
    const auto report = [&](const std::string& message) { if (host.report) host.report("Drum machine: " + message); };
    if (const Json* pads = padObject(state)) {
        for (auto it = pads->begin(); it != pads->end(); ++it)
            if (findPad(it.key()) < 0) report("there is no pad \"" + it.key() + "\"; the pads are listed in the documentation of the device state.");
            else if (!it->is_object()) report("the settings of the pad \"" + it.key() + "\" must be an object.");
    } else if (state.is_object() && !state.empty()) {
        report("the state must have the form {\"pads\": {\"kick\": {...}}}.");
    }

    const auto settings = drumPadSettings(state);
    DrumState out;
    out.padOfNote.fill(-1);
    for (std::size_t i = 0; i < settings.size(); ++i) {
        const DrumPadSettings& s = settings[i];
        DrumPad& pad = out.pads[i];
        pad.tune = static_cast<float>(s.tune);
        pad.decay = static_cast<float>(s.decay * 0.01);
        pad.tone = static_cast<float>(s.tone * 0.02 - 1.0);
        pad.punch = static_cast<float>(s.punch * 0.02 - 1.0);
        pad.noise = static_cast<float>(s.noise * 0.02 - 1.0);
        const double gain = dbToGain(s.level);
        pad.left = static_cast<float>(gain * std::sqrt(1.0 - s.pan));
        pad.right = static_cast<float>(gain * std::sqrt(1.0 + s.pan));
        pad.velocity = static_cast<float>(s.velocity * 0.01);
        pad.choke = s.choke;
        pad.start = std::min(s.start, s.end) * 0.01;
        pad.end = std::max(s.start, s.end) * 0.01;
        pad.reverse = s.reverse;
        if (!s.sample.empty()) {
            const auto id = MediaId::parse(s.sample);
            pad.sample = id ? (host.loadMedia ? host.loadMedia(*id) : nullptr) : (host.loadFile ? host.loadFile(s.sample) : nullptr);
            if (pad.sample && pad.sample->frames() < 2) pad.sample = nullptr;
            if (!pad.sample) report("the sample \"" + s.sample + "\" of the pad " + drumPads()[i].name + " could not be loaded; the pad plays the sound of the kit.");
        }
        auto& slot = out.padOfNote[static_cast<std::size_t>(s.note)];
        if (slot < 0) slot = static_cast<std::int8_t>(i);
    }
    for (const auto& [note, relative] : kRelatives) {
        auto& slot = out.padOfNote[static_cast<std::size_t>(note)];
        if (slot < 0) slot = out.padOfNote[static_cast<std::size_t>(relative)];
    }
    return out;
}

std::string drumStateHelp() {
    std::string pads, numbers;
    for (const auto& p : drumPads()) pads += std::string(pads.empty() ? "" : ", ") + p.id + " (note " + std::to_string(p.note) + ")";
    for (const auto& p : drumPadParams()) numbers += "\"" + p.id + "\": " + p.format(p.min) + " to " + p.format(p.max) + ", default " + p.format(p.def) + ". " + p.help + "\n";
    return "JSON object {\"pads\": {\"<pad>\": {settings}}}. Pads and settings that are left out keep their defaults, so write only what should differ, e.g. "
           "{\"pads\": {\"kick\": {\"tune\": -2, \"decay\": 150}, \"snare\": {\"sample\": \"f4\", \"end\": 80}}}.\n"
           "Pads: " + pads + ". Other General MIDI percussion notes play the closest pad.\n"
           "Settings of a pad (all relative to the kit chosen with the parameter kit):\n" + numbers +
           "\"note\": MIDI note 0 to 127 that plays the pad.\n"
           "\"name\": text shown in the step grid.\n"
           "\"sample\": audio file played instead of the synthesised sound: a media id of the song (\"f4\") or an absolute file path.\n"
           "\"reverse\": true plays the sample backwards.\n"
           "By default closed_hat and open_hat are in choke group 1, and the pads are spread a little over the stereo field.";
}

}  // namespace chip
}  // namespace bitlody
