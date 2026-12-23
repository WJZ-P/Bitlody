#include "api/commands/support/Reading.h"

#include "core/Edit.h"
#include "core/Music.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <utility>

namespace bitlody::cmd {

namespace {

constexpr int kMaxBar = 250'000;

void replaceAll(std::string& text, std::string_view from, std::string_view to) {
    for (std::size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) text.replace(at, from.size(), to);
}

// What people type instead of plain ASCII, above all with a Chinese keyboard.
std::string plainText(std::string_view raw) {
    std::string s = lowerCase(trimmed(raw));
    replaceAll(s, "：", ":");
    replaceAll(s, "−", "-");
    replaceAll(s, "－", "-");
    replaceAll(s, "％", "%");
    replaceAll(s, "，", ",");
    replaceAll(s, "　", " ");
    return s;
}

bool takeWord(std::string_view& text, std::string_view word) {
    if (text.substr(0, word.size()) != word) return false;
    text.remove_prefix(word.size());
    return true;
}

bool isOneOf(std::string_view text, std::initializer_list<std::string_view> words) { return std::find(words.begin(), words.end(), text) != words.end(); }

std::string quoted(const Json& value) {
    return shortened(value.is_string() ? "\"" + value.get<std::string>() + "\"" : value.dump(-1, ' ', false, Json::error_handler_t::replace), 60);
}

std::optional<int> wholeNumber(double v) {
    if (v != std::floor(v) || std::abs(v) > 1.0e9) return std::nullopt;
    return static_cast<int>(v);
}

}  // namespace

// --------------------------------------------------------------------------------------- warnings
void Warnings::add(std::string text, Level level) {
    for (const auto& i : items_)
        if (i.text == text) return;
    items_.push_back({level, std::move(text)});
}

std::vector<std::string> Warnings::take() {
    std::stable_sort(items_.begin(), items_.end(), [](const Item& a, const Item& b) { return a.level > b.level; });
    static constexpr std::size_t kMost = 5;
    std::vector<std::string> out;
    for (const auto& i : items_) {
        if (out.size() == kMost) break;
        out.push_back(i.text);
    }
    if (items_.size() > kMost) out.back() += " (and " + std::to_string(items_.size() - kMost) + " more)";
    items_.clear();
    return out;
}

// ------------------------------------------------------------------------------------- plain text
std::string_view trimmed(std::string_view s) noexcept {
    const auto blank = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!s.empty() && blank(s.front())) s.remove_prefix(1);
    while (!s.empty() && blank(s.back())) s.remove_suffix(1);
    return s;
}

std::string lowerCase(std::string_view text) {
    std::string out(text);
    for (auto& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

std::string joined(const std::vector<std::string>& parts, const std::string& separator) {
    std::string out;
    for (const auto& p : parts) out += (out.empty() ? "" : separator) + p;
    return out;
}

std::string withCommas(std::int64_t number) {
    std::string digits = std::to_string(number < 0 ? -number : number);
    for (int at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3) digits.insert(static_cast<std::size_t>(at), ",");
    return number < 0 ? "-" + digits : digits;
}

std::string shortened(const std::string& text, std::size_t bytes) {
    if (text.size() <= bytes) return text;
    std::size_t end = bytes > 3 ? bytes - 3 : 0;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xc0u) == 0x80u) --end;      // in the middle of a UTF-8 character
    return text.substr(0, end) + "...";
}

std::string plural(std::int64_t count, const std::string& noun) { return withCommas(count) + " " + noun + (count == 1 ? "" : "s"); }

int textDistance(std::string_view left, std::string_view right) {
    const std::string a = lowerCase(left), b = lowerCase(right);
    std::vector<int> row(b.size() + 1);
    std::iota(row.begin(), row.end(), 0);
    for (std::size_t i = 1; i <= a.size(); ++i) {
        int diagonal = row[0];
        row[0] = static_cast<int>(i);
        for (std::size_t j = 1; j <= b.size(); ++j) {
            const int up = row[j];
            row[j] = std::min({row[j] + 1, row[j - 1] + 1, diagonal + (a[i - 1] == b[j - 1] ? 0 : 1)});
            diagonal = up;
        }
    }
    return row[b.size()];
}

std::optional<double> takeNumber(std::string_view& text) {
    std::string_view s = text;
    double sign = 1.0;
    if (!s.empty() && (s.front() == '-' || s.front() == '+')) {
        if (s.front() == '-') sign = -1.0;
        s.remove_prefix(1);
    }
    double value = 0.0;
    bool digits = false;
    while (!s.empty() && s.front() >= '0' && s.front() <= '9') {
        value = value * 10.0 + (s.front() - '0');
        digits = true;
        s.remove_prefix(1);
    }
    if (s.size() > 1 && s.front() == '.' && s[1] >= '0' && s[1] <= '9') {
        s.remove_prefix(1);
        double unit = 0.1;
        while (!s.empty() && s.front() >= '0' && s.front() <= '9') {
            value += unit * (s.front() - '0');
            unit *= 0.1;
            digits = true;
            s.remove_prefix(1);
        }
    }
    if (!digits || value > 1.0e15) return std::nullopt;
    text = s;
    return sign * value;
}

std::string numberText(double value, int maxDecimals) {
    std::string s = edit::numberText(value, maxDecimals);
    if (s.find('.') == std::string::npos) return s;
    s.erase(s.find_last_not_of('0') + 1);
    if (s.back() == '.') s.pop_back();
    return s == "-0" ? "0" : s;
}

// ------------------------------------------------------------------------------------------- time
BarTime::BarTime(const Project& project) : map_(project), songEnd_(project.contentEnd()) {
    for (const auto& m : project.markers)
        if (m.length > 0) sections_.push_back({m.name, {m.pos, m.pos + m.length}});
}

Result<Tick> BarTime::point(std::string_view text, const std::string& name, const std::string& original, bool asEnd) const {
    const auto unclear = [&] {
        return makeError("invalid_params", name + ": " + original + " is not a position.", "Write bar:beat, counted from 1, e.g. \"9:3.5\"; \"9\" is the start of bar 9.");
    };
    text = trimmed(text);
    if (text == "start") return Tick{0};
    if (text == "end") return songEnd_;
    if (takeWord(text, "bar") || takeWord(text, "第")) text = trimmed(text);
    if (constexpr std::string_view bars = "小节"; text.size() > bars.size() && text.substr(text.size() - bars.size()) == bars) text = trimmed(text.substr(0, text.size() - bars.size()));
    std::string_view rest = text;
    const auto barNumber = takeNumber(rest);
    if (!barNumber) return unclear();

    // "9.3.2" is what the time display shows: bar, beat, sixteenth.
    if (text.find(':') == std::string_view::npos && text.find('.') != std::string_view::npos) {
        if (const auto tick = map_.parse(text)) return *tick;
        return unclear();
    }
    const auto bar = wholeNumber(*barNumber);
    if (!bar) return unclear();
    if (*bar < 1) return makeError("out_of_range", name + ": " + original + " is before the start of the song.", "Bars are counted from 1.");
    if (*bar > kMaxBar) return makeError("out_of_range", name + ": bar " + withCommas(*bar) + " is beyond the longest possible song.");
    const Tick barStart = map_.barStart(*bar - 1);
    if (rest.empty()) return barStart;
    if (!takeWord(rest, ":")) return unclear();

    const auto beat = takeNumber(rest);
    if (!beat) return unclear();
    double sixteenth = 1.0;
    if (takeWord(rest, ":")) {
        const auto s = takeNumber(rest);
        if (!s || *s < 1.0) return unclear();
        sixteenth = *s;
    }
    if (!rest.empty()) return unclear();
    const Meter meter = map_.meterAt(barStart);
    const Tick beatLength = kTicksPerBeat * 4 / meter.den;
    if (*beat < 1.0) return makeError("out_of_range", name + ": " + original + " has beat " + numberText(*beat) + ", but beats are counted from 1.", "The first beat of the bar is \"" + std::to_string(*bar) + ":1\".");
    const Tick tick = barStart + static_cast<Tick>(std::llround((*beat - 1.0) * static_cast<double>(beatLength) + (sixteenth - 1.0) * static_cast<double>(kTicks16th)));
    const Tick barEnd = barStart + map_.barLengthAt(barStart);
    if (tick > barEnd || (tick == barEnd && !asEnd))
        return makeError("out_of_range", name + ": bar " + std::to_string(*bar) + " has " + plural(meter.num, "beat") + " (" + meterText(meter) + "), so " + original + " does not exist.",
                         "The next bar starts at \"" + std::to_string(*bar + 1) + ":1\".");
    return tick;
}

Result<Tick> BarTime::position(const Json& value, const std::string& name) const {
    if (value.is_number()) {
        const double n = value.get<double>();
        if (n != std::floor(n))
            return makeError("invalid_params", name + ": " + numberText(n) + " is unclear.", "A plain number is a bar. Write bar:beat, e.g. \"" + numberText(std::floor(n)) + ":3\" for beat 3.");
        return point(numberText(n), name, numberText(n), false);
    }
    if (!value.is_string()) return makeError("invalid_params", name + ": expected a position, got " + quoted(value) + ".", "Write bar:beat, counted from 1, e.g. \"9:3.5\".");
    return point(plainText(value.get<std::string>()), name, quoted(value), false);
}

Tick BarTime::plusBars(Tick at, double bars) const {
    const int index = map_.barIndexAt(at);
    const int whole = static_cast<int>(std::floor(bars));
    const Tick inside = at - map_.barStart(index);
    const Tick target = map_.barStart(index + whole);
    const double fraction = bars - whole;
    return target + inside + static_cast<Tick>(std::llround(fraction * static_cast<double>(map_.barLengthAt(target))));
}

Tick BarTime::secondsAfter(Tick at, double seconds) const {
    return static_cast<Tick>(std::llround(map_.secondsToTicks(map_.ticksToSeconds(static_cast<double>(at)) + std::clamp(seconds, 0.0, 1.0e6)))) - at;
}

Result<Tick> BarTime::length(const Json& value, Tick at, const std::string& name) const {
    const auto unclear = [&] {
        return makeError("invalid_params", name + ": " + quoted(value) + " is not a length.", "Write beats as a number (1 = a quarter note), or \"2 bars\", \"1/16\", \"1/8t\".");
    };
    Tick ticks = 0;
    if (value.is_number()) {
        ticks = beatsToTicks(std::clamp(value.get<double>(), -1.0e6, 1.0e6));
    } else if (value.is_string()) {
        const std::string text = plainText(value.get<std::string>());
        std::string_view rest = text;
        const auto number = takeNumber(rest);
        if (!number) return unclear();
        double amount = *number;
        bool fraction = false;
        if (takeWord(rest, "/")) {
            const auto below = takeNumber(rest);
            if (!below || *below <= 0.0) return unclear();
            amount /= *below;
            fraction = true;
        }
        rest = trimmed(rest);
        if (isOneOf(rest, {"bar", "bars", "小节"})) ticks = plusBars(at, std::clamp(amount, 0.0, static_cast<double>(kMaxBar))) - at;
        else if (isOneOf(rest, {"beat", "beats", "拍"})) ticks = beatsToTicks(std::clamp(amount, -1.0e6, 1.0e6));
        else if (isOneOf(rest, {"s", "sec", "seconds", "秒"})) ticks = secondsAfter(at, amount);
        else if (isOneOf(rest, {"ms", "毫秒"})) ticks = secondsAfter(at, amount / 1000.0);
        else if (fraction && isOneOf(rest, {"", "note", "notes"})) ticks = beatsToTicks(4.0 * amount);
        else if (fraction && isOneOf(rest, {"t", "triplet", "triplets"})) ticks = beatsToTicks(4.0 * amount * 2.0 / 3.0);
        else if (fraction && isOneOf(rest, {".", "d", "dotted"})) ticks = beatsToTicks(6.0 * amount);
        else if (!fraction && rest.empty()) ticks = beatsToTicks(std::clamp(amount, -1.0e6, 1.0e6));
        else return unclear();
    } else {
        return unclear();
    }
    if (ticks <= 0) return makeError("out_of_range", name + ": a length must be greater than 0, got " + quoted(value) + ".");
    return ticks;
}

Result<Tick> BarTime::shift(const Json& value, Tick at, const std::string& name) const {
    Json size = value;
    bool back = false;
    if (value.is_number()) {
        back = value.get<double>() < 0.0;
        size = std::abs(value.get<double>());
    } else if (value.is_string()) {
        const std::string text = plainText(value.get<std::string>());
        back = !text.empty() && text.front() == '-';
        if (!text.empty() && (back || text.front() == '+')) size = text.substr(1);
    }
    const auto distance = length(size, at, name);
    return distance && back ? Result<Tick>(-*distance) : distance;
}

Result<Span> BarTime::range(const Json& value, const std::string& name) const {
    const auto unclear = [&] {
        return makeError("invalid_params", name + ": " + quoted(value) + " is not a range of bars.", "Write \"9-16\" (both included), \"9\" for one bar, \"9:3-10:2\" for a part, \"all\", or the name of a section.");
    };
    std::string text;
    if (value.is_number()) text = numberText(value.get<double>());
    else if (value.is_array() && value.size() == 2 && value[0].is_number() && value[1].is_number()) text = numberText(value[0].get<double>()) + "-" + numberText(value[1].get<double>());
    else if (value.is_string()) text = plainText(value.get<std::string>());
    else return unclear();
    if (value.is_string()) {
        const std::string original = value.get<std::string>();
        std::vector<std::string> places;
        const Section* found = nullptr;
        for (const auto& s : sections_)
            if (textDistance(s.name, trimmed(original)) == 0) {
                found = &s;
                places.push_back(shortText(s.span));
            }
        if (places.size() > 1) return makeError("ambiguous", name + ": the song has " + std::to_string(places.size()) + " sections called " + quoted(value) + ", at bars " + joined(places) + ".", "Give the bars.");
        if (found) return found->span;
    }
    for (const auto* dash : {"–", "—", "~", "～", "至", "到", "..", " to "}) replaceAll(text, dash, "-");
    for (const auto* word : {"bars", "bar", "第", "小节"}) replaceAll(text, word, "");
    const std::string_view all = trimmed(text);
    if (isOneOf(all, {"all", "song", "全部"})) {
        if (songEnd_ <= 0) return makeError("empty", name + ": the song is still empty.");
        return Span{0, songEnd_};
    }

    const auto dash = all.find('-', 1);
    const std::string_view left = trimmed(all.substr(0, dash));
    const std::string_view right = dash == std::string_view::npos ? std::string_view() : trimmed(all.substr(dash + 1));
    if (left.empty() || (dash != std::string_view::npos && right.empty())) return unclear();
    const auto isBarNumber = [](std::string_view t) { return t.find_first_not_of("0123456789") == std::string_view::npos; };
    const auto start = point(left, name, quoted(value), false);
    if (!start) return start.error();
    if (dash == std::string_view::npos) {
        if (!isBarNumber(left)) return unclear();
        return Span{*start, plusBars(*start, 1.0)};
    }
    auto end = point(right, name, quoted(value), true);
    if (!end) return end.error();
    if (isBarNumber(right)) end = plusBars(*end, 1.0);      // the last bar is included
    if (*end <= *start) {
        if (right == "end") return makeError("out_of_range", name + ": the song ends at " + this->text(songEnd_) + ", before " + this->text(*start) + ".");
        return makeError("out_of_range", name + ": " + quoted(value) + " runs backwards.", "Write the earlier bar first.");
    }
    return Span{*start, *end};
}

std::string BarTime::text(Tick position) const {
    const int bar = map_.barIndexAt(position);
    const Tick start = map_.barStart(bar);
    const Tick beat = kTicksPerBeat * 4 / map_.meterAt(position).den;
    // Enough decimals to find the same tick again.
    return std::to_string(bar + 1) + ":" + numberText(static_cast<double>(position - start) / static_cast<double>(beat) + 1.0, beat > kTicksPerBeat ? 4 : 3);
}

std::string BarTime::shortText(const Span& r) const {
    const auto onLine = [&](Tick t) { return map_.barStart(map_.barIndexAt(t)) == t; };
    if (!onLine(r.start) || !onLine(r.end) || r.empty()) return text(r.start) + "-" + text(r.end);
    const int first = map_.barIndexAt(r.start) + 1, last = map_.barIndexAt(r.end);
    return first == last ? std::to_string(first) : std::to_string(first) + "-" + std::to_string(last);
}

std::string BarTime::text(const Span& r) const {
    const std::string s = shortText(r);
    if (s.find(':') != std::string::npos) return s;
    return (s.find('-') == std::string::npos ? "bar " : "bars ") + s;
}

std::string BarTime::lengthText(Tick length, Tick at) const {
    const int bars = map_.barIndexAt(at + length) - map_.barIndexAt(at);
    if (bars > 0 && plusBars(at, bars) == at + length) return plural(bars, "bar");
    const std::string beats = numberText(ticksToBeats(length));
    return beats + (beats == "1" ? " beat" : " beats");
}

Span BarTime::barAt(Tick position) const {
    const int bar = map_.barIndexAt(position);
    return {map_.barStart(bar), map_.barStart(bar + 1)};
}

Span BarTime::wholeBars(const Span& r) const { return {barAt(r.start).start, r.empty() ? barAt(r.start).end : barAt(r.end - 1).end}; }

// ------------------------------------------------------------------------------------------- grid
Result<Grid> readGrid(const Json& value, const std::string& name) {
    const auto unclear = [&] {
        return makeError("invalid_params", name + ": " + quoted(value) + " is not a grid.", "Write \"1/4\", \"1/8\", \"1/16\", \"1/32\", or \"1/8t\", \"1/16t\" for triplets.");
    };
    std::string text;
    if (value.is_number()) text = numberText(value.get<double>());
    else if (value.is_string()) text = plainText(value.get<std::string>());
    else return unclear();
    std::string_view rest = text;
    auto number = takeNumber(rest);
    if (number && *number == 1.0 && takeWord(rest, "/")) number = takeNumber(rest);
    const auto n = number ? wholeNumber(*number) : std::nullopt;
    if (!n || !isOneOf(std::to_string(*n), {"1", "2", "4", "8", "16", "32", "64"})) return unclear();
    Grid g{kTicksPerBeat * 4 / *n, false};
    rest = trimmed(rest);
    if (isOneOf(rest, {"t", "triplet", "triplets"})) g.triplets = true;
    else if (!isOneOf(rest, {"", "th", "nd", "note", "notes"})) return unclear();
    return g;
}

std::string gridText(const Grid& g) { return "1/" + std::to_string(kTicksPerBeat * 4 / g.step) + (g.triplets ? "t" : ""); }

std::string gridText(Tick step) {
    for (int n = 1; n <= 128; n *= 2) {
        if (step * n == kTicksPerBeat * 4) return "1/" + std::to_string(n);
        if (step * n * 3 == kTicksPerBeat * 8) return "1/" + std::to_string(n) + "t";
    }
    return numberText(ticksToBeats(step)) + " beats";
}

// ----------------------------------------------------------------------------------------- values
namespace {

// "3 semitones" -> "3 st", "20 percent" -> "20 %"
void useUnitSigns(std::string& text) {
    static constexpr std::pair<const char*, const char*> kWords[] = {
        {"semitones", "st"}, {"semitone", "st"}, {"半音", "st"}, {"percent", "%"}, {"cents", "ct"}, {"cent", "ct"}, {"hertz", "hz"}, {"赫兹", "hz"},
        {"decibels", "db"}, {"分贝", "db"}, {"seconds", "s"}, {"毫秒", "ms"}, {"秒", "s"}, {"-∞", "-inf"}};
    for (const auto& [word, sign] : kWords) replaceAll(text, word, sign);
}

std::string exampleFor(const ParamSpec& spec) {
    if (spec.isChoice()) return spec.choices[static_cast<std::size_t>(spec.clamp(spec.def))];
    std::string s = spec.format(spec.def);
    s.erase(std::remove(s.begin(), s.end(), ' '), s.end());
    return s;
}

Error notAValue(const Json& value, const ParamSpec& spec, const std::string& name, std::optional<double> current) {
    if (spec.isChoice()) {
        std::string hint = "Choices: " + joined(spec.choices) + ".";
        const std::string wanted = value.is_string() ? lowerCase(value.get<std::string>()) : std::string();
        for (const auto& c : spec.choices) {
            const std::string choice = lowerCase(c);
            if (!wanted.empty() && (textDistance(wanted, choice) <= 1 || choice.find(wanted) != std::string::npos || wanted.find(choice) != std::string::npos)) {
                hint = "Did you mean \"" + c + "\"? " + hint;
                break;
            }
        }
        return makeError("invalid_params", name + ": " + quoted(value) + " is not one of the choices.", hint);
    }
    return makeError("bad_unit", name + ": " + quoted(value) + " cannot be read as a value" + (spec.unit.empty() ? "" : " in " + spec.unit) + ".",
                     "Write e.g. \"" + exampleFor(spec) + "\". Range: " + spec.format(spec.min) + " to " + spec.format(spec.max) + (current ? ", now " + spec.format(*current) : "") + ".");
}

}  // namespace

Result<double> readValue(const Json& value, const ParamSpec& spec, const std::string& name, Warnings& warnings, std::optional<double> current) {
    double v = 0.0;
    bool bare = false;
    if (value.is_boolean() && spec.isToggle()) return value.get<bool>() ? 1.0 : 0.0;
    if (value.is_number()) {
        v = value.get<double>();
        bare = true;
    } else if (value.is_string()) {
        std::string text = plainText(value.get<std::string>());
        useUnitSigns(text);
        if (text == "-inf" || text == "-inf db") return spec.unit == "dB" ? Result<double>(spec.min) : Result<double>(notAValue(value, spec, name, current));
        std::string_view rest = text;
        const auto number = takeNumber(rest);
        bare = number && rest.empty();
        // Percent of a parameter that runs from 0 to 1 (or -1 to 1).
        if (number && trimmed(rest) == "%" && spec.unit.empty() && spec.max <= 1.0 && spec.min >= -1.0) {
            v = *number / 100.0;
        } else {
            ParamSpec unlimited = spec;     // parse() limits silently, but the caller should hear about it
            unlimited.min = -1.0e12;
            unlimited.max = 1.0e12;
            const auto parsed = unlimited.parse(spec.isChoice() ? trimmed(value.get_ref<const std::string&>()) : std::string_view(text));
            if (!parsed) return notAValue(value, spec, name, current);
            v = *parsed;
        }
    } else {
        return notAValue(value, spec, name, current);
    }
    if (!std::isfinite(v)) return notAValue(value, spec, name, current);

    if (spec.isChoice()) {
        if (v != std::floor(v) || v < spec.min || v > spec.max) return notAValue(value, spec, name, current);
        return v;
    }
    if (bare && v > 0.0) {
        const bool fader = spec.curve == ParamSpec::Curve::fader;
        if (spec.unit == "dB" && (v < 1.0 || (fader && v == 1.0)))
            warnings.add(name + ": " + numberText(v) + " was taken as " + spec.format(v) + ". If you meant a factor, write \"" + levelText(gainToDb(v)) + "\".", Warnings::Level::serious);
        else if (spec.unit == "%" && v < 1.0 && spec.max >= 10.0)
            warnings.add(name + ": " + numberText(v) + " was taken as " + numberText(v) + " %. If you meant a share, write \"" + numberText(v * 100.0) + "%\".", Warnings::Level::serious);
        else if (spec.unit == "ms" && v < 1.0 && v >= spec.min)
            warnings.add(name + ": " + numberText(v) + " was taken as milliseconds. If you meant seconds, write \"" + numberText(v * 1000.0) + "ms\".", Warnings::Level::serious);
    }
    const double tolerance = 1.0e-9 * std::max(1.0, std::abs(spec.max - spec.min));
    if (v < spec.min - tolerance || v > spec.max + tolerance) {
        const double limited = spec.clamp(v);
        if (!(spec.unit == "dB" && v < spec.min && spec.min <= kSilenceDb))
            warnings.add(name + ": " + quoted(value) + " is outside of " + spec.format(spec.min) + " to " + spec.format(spec.max) + "; it is now " + spec.format(limited) + ".");
        return limited;
    }
    return spec.clamp(v);
}

Result<double> readPan(const Json& value, const std::string& name, Warnings& warnings) {
    const auto unclear = [&] { return makeError("bad_unit", name + ": " + quoted(value) + " is not a position in the stereo field.", "Write \"30L\", \"C\" or \"30R\" (100 = fully to one side)."); };
    double percent = 0.0;
    if (value.is_number()) {
        const double v = value.get<double>();
        if (std::abs(v) <= 1.0) return v;
        percent = v;
        if (std::abs(v) <= 100.0) warnings.add(name + ": " + numberText(v) + " was taken as " + panText(v / 100.0) + ".");
    } else if (value.is_string()) {
        std::string text = plainText(value.get<std::string>());
        static constexpr std::pair<const char*, const char*> kSides[] = {{"left", "l"}, {"right", "r"}, {"左", "l"}, {"右", "r"}, {"%", ""}, {" ", ""}};
        for (const auto& [word, sign] : kSides) replaceAll(text, word, sign);
        if (isOneOf(text, {"c", "center", "centre", "middle", "mid", "中", "中间", "居中"})) return 0.0;
        const bool isPercent = value.get_ref<const std::string&>().find('%') != std::string::npos;
        std::string_view rest = text;
        double side = 0.0;
        if (takeWord(rest, "l")) side = -1.0;
        else if (takeWord(rest, "r")) side = 1.0;
        const auto number = takeNumber(rest);
        if (number && side == 0.0) {
            if (takeWord(rest, "l")) side = -1.0;
            else if (takeWord(rest, "r")) side = 1.0;
        }
        if (!rest.empty() || (!number && side == 0.0)) return unclear();
        if (side == 0.0) {
            if (!isPercent && std::abs(*number) <= 1.0) return *number;
            percent = *number;
        } else {
            percent = side * (number ? std::abs(*number) : 100.0);
        }
    } else {
        return unclear();
    }
    if (std::abs(percent) > 100.0) return unclear();
    return percent / 100.0;
}

Result<double> readShare(const Json& value, const std::string& name, double max) {
    const auto unclear = [&] { return makeError("invalid_params", name + ": " + quoted(value) + " is not an amount.", "Write a percentage from 0% to " + numberText(max * 100.0) + "%, e.g. \"70%\"."); };
    double v = 0.0;
    if (value.is_number()) {
        v = value.get<double>();
        if (std::abs(v) > 1.0) v /= 100.0;
    } else if (value.is_string()) {
        const std::string text = plainText(value.get<std::string>());
        std::string_view rest = text;
        const auto number = takeNumber(rest);
        rest = trimmed(rest);
        if (!number || !isOneOf(rest, {"", "%", "percent"})) return unclear();
        v = rest.empty() && std::abs(*number) <= 1.0 ? *number : *number / 100.0;
    } else {
        return unclear();
    }
    if (!(v >= 0.0 && v <= max + 1.0e-9)) return unclear();
    return std::min(v, max);
}

Result<Key> readKey(const std::string& text, const std::string& name) {
    const std::string_view all = trimmed(text);
    std::optional<int> root;
    std::string_view rest = all;
    for (std::size_t n = std::min<std::size_t>(all.size(), 4); n > 0 && !root; --n)
        if ((root = parsePitchClass(all.substr(0, n)))) rest = trimmed(all.substr(n));
    if (!root) return makeError("invalid_params", name + ": \"" + text + "\" is not a key.", "Write the root and the scale, e.g. \"A minor\", \"F# dorian\", \"Bb major\".");
    if (rest == "M") return Key{*root, "major"};
    const std::string scale = lowerCase(rest);
    if (scale.empty() || scale == "大调") return Key{*root, "major"};
    if (scale == "m" || scale == "小调") return Key{*root, "minor"};
    if (const auto* s = findScale(scale)) return Key{*root, s->id};
    std::vector<std::string> ids;
    for (const auto& s : allScales()) {
        if (rest == s.nameZh || scale == lowerCase(s.name)) return Key{*root, s.id};
        ids.emplace_back(s.id);
    }
    return makeError("invalid_params", name + ": there is no scale \"" + std::string(rest) + "\".", "Scales: " + joined(ids) + ".");
}

Result<Meter> readMeter(const std::string& text, const std::string& name) {
    const std::string plain = plainText(text);
    std::string_view rest = plain;
    const auto num = takeNumber(rest);
    const bool slash = takeWord(rest, "/");
    const auto den = slash ? takeNumber(rest) : std::nullopt;
    const auto n = num ? wholeNumber(*num) : std::nullopt, d = den ? wholeNumber(*den) : std::nullopt;
    if (!n || !d || !rest.empty() || *n < 1 || *n > 32 || !isOneOf(std::to_string(*d), {"1", "2", "4", "8", "16", "32"}))
        return makeError("invalid_params", name + ": \"" + text + "\" is not a meter.", "Write it like \"3/4\", \"6/8\" or \"7/8\".");
    Meter m;
    m.num = *n;
    m.den = *d;
    return m;
}

Result<int> readPitch(const Json& value, const std::string& name) {
    std::optional<int> pitch;
    if (value.is_number()) {
        const auto n = wholeNumber(value.get<double>());
        if (n && *n >= 0 && *n <= 127) pitch = n;
    } else if (value.is_string()) {
        pitch = parseNoteName(trimmed(value.get_ref<const std::string&>()));
    }
    if (!pitch) return makeError("invalid_params", name + ": " + quoted(value) + " is not a pitch.", "Write a note with its octave such as \"F#4\" (C4 = middle C = 60), or a number from 0 to 127.");
    return *pitch;
}

std::string levelText(double db) { return db <= kSilenceDb ? "-inf dB" : edit::numberText(db, 1) + " dB"; }

std::string panText(double pan) {
    const int percent = static_cast<int>(std::lround(pan * 100.0));
    return percent == 0 ? "C" : std::to_string(std::abs(percent)) + (percent < 0 ? "L" : "R");
}

bool prefersFlats(const Key& key) noexcept {
    const auto* scale = findScale(key.scale);
    const auto has = [&](int step) { return scale && std::find(scale->steps.begin(), scale->steps.end(), step) != scale->steps.end(); };
    const int major = static_cast<int>(floorMod(key.root + (has(3) && !has(4) ? 3 : 0), 12));   // the relative major key
    return major == 5 || major == 10 || major == 3 || major == 8 || major == 1;
}

std::string keyText(const Key& key) {
    std::string scale = key.scale;
    std::replace(scale.begin(), scale.end(), '_', ' ');
    return pitchClassName(key.root, prefersFlats(key)) + " " + scale;
}

std::string clockText(double seconds) {
    const auto whole = static_cast<std::int64_t>(std::floor(std::max(0.0, seconds)));
    return std::to_string(whole / 60) + ":" + (whole % 60 < 10 ? "0" : "") + std::to_string(whole % 60);
}

std::string meterText(const Meter& m) { return std::to_string(m.num) + "/" + std::to_string(m.den); }

}  // namespace bitlody::cmd
