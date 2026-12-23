#include "devices/chip/ChipState.h"

#include "devices/chip/ChipInstruments.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <initializer_list>
#include <numeric>
#include <string>
#include <vector>

namespace bitlody {

const std::vector<ChipWaveInfo>& chipWaves() {
    static const std::vector<ChipWaveInfo> waves = {
        {"triangle", "Triangle", "三角", "89ABCDEFFEDCBA987654321001234567"},
        {"sine", "Sine", "正弦", "8ABCDEFFFFEDCBA87543210000123457"},
        {"saw", "Saw", "锯齿", "00112233445566778899AABBCCDDEEFF"},
        {"square", "Square", "方波", "FFFFFFFFFFFFFFFF0000000000000000"},
        {"bass", "Bass", "贝斯", "DFFFEDCCCCBBAAAA998776543100137A"},
        {"organ", "Organ", "风琴", "BEEEFEBBEEA88645AB97751144101114"},
        {"reed", "Reed", "簧管", "BFFDCDDCCDDCDFFB4002322332232004"},
        {"brass", "Brass", "铜管", "DFECA999888988888877888777641027"},
        {"strings", "Strings", "弦乐", "CFCCCBBBAA9998887776665544433303"},
        {"harp", "Harp", "竖琴", "DFFEEEEFFEEEEFFDB97653100135679B"},
        {"vocal", "Vocal", "人声", "EFB779BA999999987667788400487327"},
        {"bell", "Bell", "铃", "AA8A9997AFC986774795200452564324"},
        {"glass", "Glass", "玻璃", "ABAABACFFCABAABA5455453003545545"},
        {"buzz", "Buzz", "蜂鸣", "FF900000000000000000000000000000"},
        {"metal", "Metal", "金属", "FAAE9CD3044DE07D2C17D454B4F77898"},
    };
    return waves;
}

namespace {

using Report = std::function<void(const std::string&)>;

void tell(const Report& report, const std::string& message) {
    if (report) report(message);
}

std::array<int, 32> stepsOf(const char* hex) {
    std::array<int, 32> out{};
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = hex[i] <= '9' ? hex[i] - '0' : hex[i] - 'A' + 10;
    return out;
}

std::array<int, 32> parseWave(const Json& state, const Report& report) {
    const auto standard = [] { return stepsOf(chipWaves().front().steps); };
    const auto it = state.is_object() ? state.find("wave") : state.end();
    if (!state.is_object() || it == state.end() || it->is_null()) return standard();
    if (it->is_string()) {
        const auto name = it->get<std::string>();
        for (const auto& w : chipWaves())
            if (name == w.id) return stepsOf(w.steps);
        tell(report, "Chip synth: there is no wave named \"" + name + "\"; using a triangle. Give a list of 32 levels from 0 to 15 or one of the names in the documentation of the device state.");
        return standard();
    }
    const bool usable = it->is_array() && it->size() >= 2 && it->size() <= 1024 && std::all_of(it->begin(), it->end(), [](const Json& v) { return v.is_number(); });
    if (!usable) {
        tell(report, "Chip synth: \"wave\" must be a list of 32 levels from 0 to 15 or the name of a wave; using a triangle.");
        return standard();
    }
    std::array<int, 32> out{};
    for (std::size_t i = 0; i < out.size(); ++i)        // other lengths are stretched to 32 steps
        out[i] = static_cast<int>(std::lround(std::clamp((*it)[i * it->size() / out.size()].get<double>(), 0.0, 15.0)));
    return out;
}

chip::Sequence parseSequence(const Json& state, const char* key, const char* loopKey, double min, double max, double scale, chip::Sequence standard, const Report& report) {
    if (!state.is_object()) return standard;
    const auto it = state.find(key);
    if (it == state.end() || it->is_null()) return standard;
    const bool usable = it->is_array() && !it->empty() && std::all_of(it->begin(), it->end(), [](const Json& v) { return v.is_number(); });
    if (!usable) {
        tell(report, std::string("Chip synth: \"") + key + "\" must be a list of numbers with at least one entry; ignored.");
        return standard;
    }
    if (it->size() > static_cast<std::size_t>(chip::Sequence::kMaxSteps))
        tell(report, std::string("Chip synth: \"") + key + "\" is longer than " + std::to_string(chip::Sequence::kMaxSteps) + " steps; the rest is ignored.");
    chip::Sequence s;
    s.size = static_cast<int>(std::min(it->size(), static_cast<std::size_t>(chip::Sequence::kMaxSteps)));
    for (std::size_t i = 0; i < static_cast<std::size_t>(s.size); ++i) s.values[i] = static_cast<float>(std::clamp((*it)[i].get<double>(), min, max) * scale);
    const auto loop = state.find(loopKey);
    if (loop != state.end() && loop->is_number()) s.loop = static_cast<int>(std::clamp(loop->get<double>(), 0.0, s.size - 1.0));
    return s;
}

chip::Sequence listOf(std::initializer_list<float> values) {
    chip::Sequence s;
    s.size = static_cast<int>(values.size());
    std::copy(values.begin(), values.end(), s.values.begin());
    return s;
}

}  // namespace

std::array<int, 32> chipWaveSteps(const Json& state) { return parseWave(state, {}); }

namespace chip {

ChipState parseChipState(const Json& state, const Report& report) {
    ChipState out;
    const auto steps = parseWave(state, report);
    const float mean = static_cast<float>(std::accumulate(steps.begin(), steps.end(), 0)) / static_cast<float>(steps.size());
    for (std::size_t i = 0; i < steps.size(); ++i) out.wave[i] = (static_cast<float>(steps[i]) - mean) / 7.5f;
    out.arp = parseSequence(state, "arp", "arpLoop", -60.0, 60.0, 1.0, listOf({0.0f, 4.0f, 7.0f, 12.0f}), report);
    out.duty = parseSequence(state, "duty", "dutyLoop", 1.0, 99.0, 0.01, listOf({0.125f, 0.25f, 0.5f, 0.25f}), report);
    return out;
}

std::string chipStateHelp() {
    std::string names;
    for (const auto& w : chipWaves()) names += std::string(names.empty() ? "" : ", ") + "\"" + w.id + "\"";
    return "JSON object, every key is optional.\n"
           "\"wave\": the drawn wave played by oscillators set to \"wavetable\": 32 levels from 0 to 15, e.g. [8,9,10,11,12,13,14,15,15,14,13,12,11,10,9,8,7,6,5,4,3,2,1,0,0,1,2,3,4,5,6,7] "
           "(lists of another length are stretched to 32), or one of these names: " + names + ". Default \"triangle\".\n"
           "\"arp\": semitones the arpeggio steps through when the parameter arp is loop or once, 1 to 64 numbers from -60 to 60. Default [0,4,7,12]. Minor chord: [0,3,7,12]. Coin: [0,5] with arp = once.\n"
           "\"arpLoop\": index of the step to return to after the last one, default 0. {\"arp\": [12,0,4,7], \"arpLoop\": 1} plays the octave only once.\n"
           "\"duty\": pulse widths in percent the duty sequence steps through when duty_seq is loop or once, 1 to 64 numbers from 1 to 99. Default [12.5,25,50,25].\n"
           "\"dutyLoop\": index of the step to return to after the last one, default 0.";
}

}  // namespace chip
}  // namespace bitlody
