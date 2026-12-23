#include "ui/mixer/Levels.h"

#include "core/Types.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace bitlody::ui::mixer {

namespace {

// Lower case, without spaces, and with the signs people get from other programs or a Chinese keyboard replaced.
std::string tidy(const std::string& text) {
    static constexpr struct { const char* from; const char* to; } kSame[] = {{"−", "-"}, {"–", "-"}, {"－", "-"}, {"＋", "+"}, {"＝", "="}, {"．", "."}, {"。", "."}, {",", "."}, {"∞", "inf"}, {"左", "l"}, {"右", "r"}, {"中", "c"}};
    std::string out;
    for (std::size_t i = 0; i < text.size();) {
        bool replaced = false;
        for (const auto& same : kSame) {
            const std::string_view from(same.from);
            if (text.compare(i, from.size(), from) != 0) continue;
            out += same.to;
            i += from.size();
            replaced = true;
            break;
        }
        if (replaced) continue;
        const auto c = static_cast<unsigned char>(text[i++]);
        if (std::isspace(c) == 0) out += static_cast<char>(std::tolower(c));
    }
    return out;
}

// The number at the start of a text, and what comes behind it.
struct Number {
    double value = 0.0;
    std::string rest;
};
std::optional<Number> leadingNumber(const std::string& text) {
    if (text.empty()) return std::nullopt;
    char* end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    if (end == text.c_str() || !std::isfinite(v)) return std::nullopt;
    return Number{v, std::string(end)};
}

// "+=2" and "-=2": the change. The sign belongs to the operator.
std::optional<Number> relative(const std::string& text) {
    if (text.size() < 3 || text[1] != '=' || (text[0] != '+' && text[0] != '-')) return std::nullopt;
    auto n = leadingNumber(text.substr(2));
    if (n && text[0] == '-') n->value = -n->value;
    return n;
}

}  // namespace

float placeOfDb(double db) noexcept { return db <= kSilenceDb ? 0.0f : static_cast<float>(std::min(1.0, std::pow(10.0, (db - kTopDb) / 80.0))); }

float decibels(float gain) noexcept { return static_cast<float>(gainToDb(static_cast<double>(gain))); }

std::string levelText(double db, bool withUnit) {
    if (db <= kSilenceDb) return withUnit ? "-inf dB" : "-inf";
    double shown = std::round(db * 10.0) / 10.0;
    if (shown == 0.0) shown = 0.0;                          // never "-0.0"
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), shown > 0.0 ? "+%.1f%s" : "%.1f%s", shown, withUnit ? " dB" : "");
    return buffer;
}

std::string panText(double pan) {
    const int percent = static_cast<int>(std::lround(pan * 100.0));
    if (percent == 0) return "C";
    return (percent < 0 ? "L" : "R") + std::to_string(std::abs(percent));
}

std::optional<double> parseLevel(const std::string& text, double now) {
    const std::string s = tidy(text);
    const auto unit = [](const Number& n) { return n.rest.empty() || n.rest == "db"; };
    if (const auto by = relative(s)) {
        if (!unit(*by)) return std::nullopt;
        // From silence there is no way up in decibels: the change is taken as the level itself.
        return std::clamp(now <= kSilenceDb ? by->value : now + by->value, kSilenceDb, kTopDb);
    }
    if (s == "-inf" || s == "inf" || s == "-infdb" || s == "off") return kSilenceDb;
    const auto n = leadingNumber(s);
    if (!n || !unit(*n)) return std::nullopt;
    return std::clamp(n->value, kSilenceDb, kTopDb);
}

std::optional<double> parsePan(const std::string& text, double now) {
    std::string s = tidy(text);
    if (const auto by = relative(s)) return by->rest.empty() || by->rest == "%" ? std::optional(std::clamp(now + by->value / 100.0, -1.0, 1.0)) : std::nullopt;
    if (s == "c" || s == "center" || s == "centre") return 0.0;
    double side = 0.0;
    if (!s.empty() && (s.front() == 'l' || s.front() == 'r')) {
        side = s.front() == 'l' ? -1.0 : 1.0;
        s.erase(0, 1);
    } else if (!s.empty() && (s.back() == 'l' || s.back() == 'r')) {
        side = s.back() == 'l' ? -1.0 : 1.0;
        s.pop_back();
    }
    if (side != 0.0 && s.empty()) return side;               // just "L": all the way
    const auto n = leadingNumber(s);
    if (!n || !(n->rest.empty() || n->rest == "%")) return std::nullopt;
    const double value = n->value / 100.0;
    return std::clamp(side == 0.0 ? value : side * std::abs(value), -1.0, 1.0);
}

float restingAt(float position, float mark, float rest) noexcept {
    const float away = position - mark, distance = std::abs(away), caughtUp = rest * 4.0f;
    if (distance <= rest) return mark;
    if (distance >= caughtUp) return position;
    return mark + std::copysign((distance - rest) * caughtUp / (caughtUp - rest), away);
}

}  // namespace bitlody::ui::mixer
