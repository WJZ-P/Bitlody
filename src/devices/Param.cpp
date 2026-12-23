#include "devices/Param.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace bitlody {

double ParamSpec::clamp(double v) const noexcept {
    if (!(v == v)) return def;   // NaN
    v = std::clamp(v, min, max);
    return integer || isChoice() ? std::round(v) : v;
}

double ParamSpec::toNormal(double v) const noexcept {
    v = clamp(v);
    if (max <= min) return 0.0;
    switch (curve) {
        case Curve::log: return std::log(v / min) / std::log(max / min);
        case Curve::square: return std::sqrt((v - min) / (max - min));
        case Curve::fader: return v <= min ? 0.0 : std::pow(10.0, (v - max) / 80.0);    // gain = n^4
        case Curve::linear: break;
    }
    return (v - min) / (max - min);
}

double ParamSpec::fromNormal(double n) const noexcept {
    n = std::clamp(n, 0.0, 1.0);
    double v = min;
    switch (curve) {
        case Curve::log: v = min * std::pow(max / min, n); break;
        case Curve::square: v = min + (max - min) * n * n; break;
        case Curve::fader: v = n <= 0.0 ? min : max + 80.0 * std::log10(n); break;
        case Curve::linear: v = min + (max - min) * n; break;
    }
    return clamp(v);
}

std::string ParamSpec::format(double v, bool chinese) const {
    v = clamp(v);
    if (isChoice()) {
        const auto i = static_cast<std::size_t>(v);
        return chinese && i < choicesZh.size() ? choicesZh[i] : i < choices.size() ? choices[i] : std::string();
    }
    char buf[48];
    const auto print = [&](const char* f, double x) { std::snprintf(buf, sizeof(buf), f, x); return std::string(buf); };
    if (integer) return print("%.0f", v) + (unit.empty() ? "" : " " + unit);
    if (unit == "Hz") return v >= 1000.0 ? print("%.2f kHz", v / 1000.0) : v >= 100.0 ? print("%.0f Hz", v) : print("%.1f Hz", v);
    if (unit == "ms") return v >= 1000.0 ? print("%.2f s", v / 1000.0) : v >= 100.0 ? print("%.0f ms", v) : v >= 10.0 ? print("%.1f ms", v) : print("%.2f ms", v);
    if (unit == "dB") return v <= -96.0 ? "-inf dB" : print("%.1f dB", v);
    if (unit == "%") return print("%.0f%%", v);
    const double range = max - min;
    return print(range >= 100 ? "%.0f" : range >= 10 ? "%.1f" : "%.2f", v) + (unit.empty() ? "" : " " + unit);
}

std::optional<double> ParamSpec::parse(std::string_view text) const {
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    if (text.empty()) return std::nullopt;
    const auto lower = [](std::string_view s) { std::string o(s); for (auto& c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return o; };
    const std::string s = lower(text);
    for (std::size_t i = 0; i < choices.size(); ++i)
        if (s == lower(choices[i]) || (i < choicesZh.size() && text == choicesZh[i])) return static_cast<double>(i);
    if (s == "-inf" || s == "-inf db") return clamp(-1.0e9);
    char* end = nullptr;
    double v = std::strtod(s.c_str(), &end);
    if (end == s.c_str()) return std::nullopt;
    std::string suffix(end);
    suffix.erase(std::remove(suffix.begin(), suffix.end(), ' '), suffix.end());
    if (suffix == "k" || suffix == "khz") v *= 1000.0;
    else if (suffix == "s" && unit == "ms") v *= 1000.0;
    else if (suffix == "ms" && unit == "s") v /= 1000.0;
    else if (!suffix.empty() && suffix != lower(unit)) return std::nullopt;
    return clamp(v);
}

ParamSpec ParamSpec::linear(std::string id, std::string name, std::string zh, double min, double max, double def, std::string unit) {
    ParamSpec p;
    p.id = std::move(id); p.name = std::move(name); p.nameZh = std::move(zh);
    p.min = min; p.max = max; p.def = def; p.unit = std::move(unit);
    return p;
}
ParamSpec ParamSpec::freq(std::string id, std::string name, std::string zh, double min, double max, double def) {
    auto p = linear(std::move(id), std::move(name), std::move(zh), min, max, def, "Hz");
    p.curve = Curve::log;
    return p;
}
ParamSpec ParamSpec::time(std::string id, std::string name, std::string zh, double min, double max, double def) {
    auto p = linear(std::move(id), std::move(name), std::move(zh), min, max, def, "ms");
    p.curve = Curve::log;
    return p;
}
ParamSpec ParamSpec::db(std::string id, std::string name, std::string zh, double min, double max, double def) { return linear(std::move(id), std::move(name), std::move(zh), min, max, def, "dB"); }
ParamSpec ParamSpec::percent(std::string id, std::string name, std::string zh, double def, double min, double max) { return linear(std::move(id), std::move(name), std::move(zh), min, max, def, "%"); }
ParamSpec ParamSpec::whole(std::string id, std::string name, std::string zh, int min, int max, int def, std::string unit) {
    auto p = linear(std::move(id), std::move(name), std::move(zh), min, max, def, std::move(unit));
    p.integer = true;
    return p;
}
ParamSpec ParamSpec::choice(std::string id, std::string name, std::string zh, std::vector<std::string> choices, int def, std::vector<std::string> choicesZh) {
    auto p = linear(std::move(id), std::move(name), std::move(zh), 0, static_cast<double>(choices.size()) - 1, def);
    p.choices = std::move(choices);
    p.choicesZh = std::move(choicesZh);
    return p;
}
ParamSpec ParamSpec::toggle(std::string id, std::string name, std::string zh, bool def) {
    return choice(std::move(id), std::move(name), std::move(zh), {"off", "on"}, def ? 1 : 0, {"关", "开"});
}

const ParamSpec* mixerParam(std::string_view param) noexcept {
    static const ParamSpec volume = [] { auto p = ParamSpec::db("volume", "Volume", "音量", -96, 12, 0); p.curve = ParamSpec::Curve::fader; return p; }();
    static const ParamSpec pan = ParamSpec::linear("pan", "Pan", "声像", -1, 1, 0);
    static const ParamSpec mute = ParamSpec::toggle("mute", "Mute", "静音", false);
    static const ParamSpec send = [] { auto p = ParamSpec::db("send", "Send", "发送", -96, 12, -12); p.curve = ParamSpec::Curve::fader; return p; }();
    if (param == "volume") return &volume;
    if (param == "pan") return &pan;
    if (param == "mute") return &mute;
    if (param.substr(0, 5) == "send:") return &send;
    return nullptr;
}

}  // namespace bitlody
