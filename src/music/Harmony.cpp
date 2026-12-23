#include "music/Harmony.h"

#include "core/Edit.h"
#include "music/Rhythm.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <numeric>
#include <utility>

namespace bitlody::music {

namespace {

constexpr std::array<int, 7> kMajor{0, 2, 4, 5, 7, 9, 11}, kMinor{0, 2, 3, 5, 7, 8, 10};

int mod12(int x) noexcept { return static_cast<int>(floorMod(x, 12)); }

bool take(std::string_view& s, std::string_view prefix) noexcept {
    if (s.substr(0, prefix.size()) != prefix) return false;
    s.remove_prefix(prefix.size());
    return true;
}

}  // namespace

// ------------------------------------------------------------------------------------------- keys
std::array<int, 7> scaleDegrees(const Key& key) {
    const auto* scale = findScale(key.scale);
    if (scale == nullptr) return kMajor;
    if (scale->steps.size() == 7) {
        std::array<int, 7> out{};
        std::copy(scale->steps.begin(), scale->steps.end(), out.begin());
        return out;
    }
    const auto has = [&](int step) { return std::find(scale->steps.begin(), scale->steps.end(), step) != scale->steps.end(); };
    const bool minor = has(4) ? false : has(3) || has(10);
    return minor ? kMinor : kMajor;
}

std::string spellPitchClass(int pitchClass, const Key& key) {
    // On the circle of fifths (F -1, C 0, G 1 ... F# 6, C# 7; Bb -2 ... Gb -6) the names used in a key are the
    // twelve from five below its tonic to six above. Where the tonic is follows from the key signature, that is
    // from the major key with the same notes.
    const auto degrees = scaleDegrees(key);
    const bool minor = degrees[2] == 3;
    int parent = minor ? key.root + 3 : key.root;
    for (std::size_t d = 0; d < 7; ++d) {
        bool same = true;
        for (std::size_t i = 0; i < 7; ++i) same = same && mod12(kMajor[(d + i) % 7] - kMajor[d]) == degrees[i];
        if (same) parent = key.root - kMajor[d];
    }
    int signature = mod12(parent * 7);
    if (signature > 6 || (signature == 6 && minor)) signature -= 12;
    const int tonic = signature - 1 + mod12(key.root * 7 - signature + 1);         // the seven notes lie from one below to five above

    static constexpr std::array<int, 12> flatPosition{0, -5, 0, -3, 0, 0, -6, 0, -4, 0, -2, 0};
    return pitchClassName(pitchClass, flatPosition[static_cast<std::size_t>(mod12(pitchClass))] >= tonic - 5);
}

std::string spellPitch(int pitch, const Key& key) { return spellPitchClass(pitch, key) + std::to_string(floorDiv(pitch, 12) - 1); }

// ------------------------------------------------------------------------------------ progressions
const ChordSpan* Progression::at(Tick tick) const noexcept {
    for (const auto& c : chords)
        if (tick >= c.start && tick < c.end()) return &c;
    return nullptr;
}

namespace {

struct Numeral {
    int degree = 0;                     // 0..6
    int accidental = 0;
    bool upper = true;
};

// Reads "bVII" or "iv" from the front of `s`.
std::optional<Numeral> takeNumeral(std::string_view& s) noexcept {
    std::string_view rest = s;
    Numeral n;
    for (;;) {
        if (take(rest, "b") || take(rest, "\xE2\x99\xAD")) --n.accidental;
        else if (take(rest, "#") || take(rest, "\xE2\x99\xAF")) ++n.accidental;
        else break;
    }
    static constexpr std::string_view upper[] = {"I", "II", "III", "IV", "V", "VI", "VII"}, lower[] = {"i", "ii", "iii", "iv", "v", "vi", "vii"};
    std::size_t length = 0;
    for (int d = 0; d < 7; ++d)
        for (const auto name : {upper[d], lower[d]})
            if (name.size() > length && rest.substr(0, name.size()) == name) {
                length = name.size();
                n.degree = d;
                n.upper = name == upper[d];
            }
    if (length == 0 || (length < rest.size() && std::string_view("IViv").find(rest[length]) != std::string_view::npos)) return std::nullopt;
    s = rest.substr(length);
    return n;
}

int thirdAbove(const std::array<int, 7>& scale, int degree) noexcept { return mod12(scale[static_cast<std::size_t>((degree + 2) % 7)] - scale[static_cast<std::size_t>(degree)]); }
int fifthAbove(const std::array<int, 7>& scale, int degree) noexcept { return mod12(scale[static_cast<std::size_t>((degree + 4) % 7)] - scale[static_cast<std::size_t>(degree)]); }

int numeralRoot(const Numeral& n, const std::array<int, 7>& scale) noexcept {
    const auto d = static_cast<std::size_t>(n.degree);
    if (n.accidental < 0) return kMajor[d] + n.accidental;
    // The seventh degree with a minor or diminished chord is the leading tone, also in minor.
    const int natural = n.degree == 6 && !n.upper && n.accidental == 0 && scale[6] == 10 ? 11 : scale[d];
    return natural + n.accidental;
}

std::optional<Chord> makeChord(int root, std::string quality, int bass, const Key& key) {
    if (!quality.empty() && (quality.front() == 'b' || quality.front() == '#')) quality = "(" + quality + ")";      // or it would alter the root
    std::string name = spellPitchClass(key.root + root, key) + quality;
    if (bass >= 0) name += "/" + spellPitchClass(key.root + bass, key);
    return parseChord(name);
}

std::optional<Chord> chordFromNumeral(std::string_view text, const Key& key) {
    const auto scale = scaleDegrees(key);
    const auto n = takeNumeral(text);
    if (!n) return std::nullopt;
    int root = numeralRoot(*n, scale), bass = -1;
    bool secondary = false;
    if (const auto slash = text.rfind('/'); slash != std::string_view::npos && text.substr(slash) != "/9") {    // not in "I6/9"
        std::string_view below = text.substr(slash + 1);
        text = text.substr(0, slash);
        if (below.size() == 1 && below[0] >= '1' && below[0] <= '7') {
            bass = scale[static_cast<std::size_t>(below[0] - '1')];
        } else {
            const auto target = takeNumeral(below);
            if (!target || !below.empty()) return std::nullopt;
            secondary = n->degree == 4 || n->degree == 6 || n->degree == 1;
            if (secondary) root = numeralRoot(*target, scale) + kMajor[static_cast<std::size_t>(n->degree)] + n->accidental;
            else bass = numeralRoot(*target, scale);
        }
    }

    std::string quality(text);
    if (!n->upper) {
        const auto starts = [&](std::string_view prefix) { return text.substr(0, prefix.size()) == prefix; };
        const bool given = starts("dim") || starts("\xC2\xB0") || starts("o") || starts("\xC3\xB8") || starts("+") || starts("aug") || (starts("m") && !starts("maj"));
        const bool leadingTone = n->degree == 6 && n->accidental == 0;
        const bool diminished = leadingTone || (!secondary && n->accidental == 0 && thirdAbove(scale, n->degree) == 3 && fifthAbove(scale, n->degree) == 6);
        if (!given) quality = diminished && text.empty() ? "dim" : diminished && text == "7" ? "m7b5" : "m" + quality;
    }
    return makeChord(root, quality, bass, key);
}

std::optional<Chord> chordFromDegree(int degree, const Key& key) {
    const auto scale = scaleDegrees(key);
    const int third = thirdAbove(scale, degree), fifth = fifthAbove(scale, degree);
    std::string quality = third == 3 ? "m" : third == 4 ? "" : third < 3 ? "sus2" : "sus4";
    if (fifth == 6) quality = third == 3 ? "dim" : quality + "b5";
    if (fifth == 8) quality = third == 4 ? "aug" : quality + "#5";
    return makeChord(scale[static_cast<std::size_t>(degree)], quality, -1, key);
}

bool isRest(std::string_view s) noexcept { return s == "N.C." || s == "NC" || s == "N.C" || s == "n.c." || s == "nc"; }

struct Token {
    std::string_view text;
    int column = 1;                     // in characters
};

// Splits the text at spaces and bar lines, dropping commas, dashes and arrows between chords.
std::vector<std::vector<Token>> splitBars(std::string_view text, bool& barLines) {
    static constexpr std::string_view separators[] = {" ", "\t", "\r", "\n", ",", ";", "->", "\xE2\x80\x93", "\xE2\x80\x94", "\xE2\x86\x92", "\xEF\xBC\x8C", "\xE3\x80\x81", "\xE3\x80\x80"};
    static constexpr std::string_view bars[] = {"|", "\xEF\xBD\x9C"};
    std::vector<std::vector<Token>> out(1);
    std::size_t i = 0, start = 0;
    int column = 1, startColumn = 1;
    const auto flush = [&] {
        if (i > start) out.back().push_back({text.substr(start, i - start), startColumn});
    };
    const auto skip = [&](std::size_t bytes) {
        flush();
        i += bytes;
        ++column;
        start = i;
        startColumn = column;
    };
    // A dash may be part of a chord ("C-7") or stand between two ("I-V-vi", "Am-F").
    const auto dashSeparates = [&] {
        if (i == start) return true;
        std::string_view next = text.substr(i + 1);
        if (next.empty()) return false;
        if (next.front() >= 'A' && next.front() <= 'G') return true;
        const bool digits = text.substr(start, i - start).find_first_not_of("1234567") == std::string_view::npos;
        return digits || takeNumeral(next).has_value();
    };
    while (i < text.size()) {
        const std::string_view rest = text.substr(i);
        const auto separator = std::find_if(std::begin(separators), std::end(separators), [&](std::string_view s) { return rest.substr(0, s.size()) == s; });
        const auto bar = std::find_if(std::begin(bars), std::end(bars), [&](std::string_view s) { return rest.substr(0, s.size()) == s; });
        if (separator != std::end(separators)) {
            skip(separator->size());
        } else if (bar != std::end(bars)) {
            skip(bar->size());
            barLines = true;
            out.emplace_back();
        } else if (rest.front() == '-' && dashSeparates()) {
            skip(1);
        } else {
            if ((static_cast<unsigned char>(rest.front()) & 0xC0) != 0x80) ++column;    // counts characters, not bytes
            ++i;
        }
    }
    flush();
    return out;
}

}  // namespace

std::optional<Chord> readChord(std::string_view text, const Key& key) {
    if (text.size() == 1 && text[0] >= '1' && text[0] <= '7') return chordFromDegree(text[0] - '1', key);
    auto chord = chordFromNumeral(text, key);
    return chord ? chord : parseChord(text);
}

Result<Progression> parseProgression(std::string_view text, const Key& key, const Meter& meter) {
    using edit::beatsText;
    Progression out;
    out.meter = meter;
    const Tick barLength = barTicks(meter);
    bool barLines = false;
    auto bars = splitBars(text, barLines);
    if (!bars.empty() && bars.front().empty()) bars.erase(bars.begin());
    if (!bars.empty() && bars.back().empty()) bars.pop_back();
    if (bars.empty()) return makeError("invalid_params", "The chord progression is empty.", "Write for example \"Am F C G\" or \"vi IV I V\".");
    if (!barLines) {                                // every chord is a bar of its own
        std::vector<std::vector<Token>> single;
        for (const auto& token : bars.front()) single.push_back({token});
        bars = std::move(single);
    }

    struct Cell {
        enum class Kind { chord, hold, repeat } kind = Kind::chord;
        Chord chord;
        Tick length = 0;                            // 0 = not given
    };
    std::string problems;
    int problemCount = 0;
    const auto complain = [&](const std::string& what) {
        if (++problemCount <= 5) problems += (problems.empty() ? "" : " ") + what;
    };
    const auto place = [](const Token& t) { return "\"" + std::string(t.text) + "\" (column " + std::to_string(t.column) + ")"; };

    constexpr std::size_t kMaxChords = 1000;
    constexpr Tick kMaxLength = 16384 * kTicksPerBeat;
    Tick lastBar = 0;                               // where the previous bar starts
    for (std::size_t b = 0; b < bars.size() && out.chords.size() < kMaxChords; ++b) {
        const std::string barName = "Bar " + std::to_string(b + 1);
        std::vector<Cell> cells;
        const int problemsBefore = problemCount;
        for (const auto& token : bars[b]) {
            std::string_view s = token.text;
            Cell cell;
            if (const auto colon = s.rfind(':'); colon != std::string_view::npos) {
                std::string_view beats = s.substr(colon + 1);
                cell.length = takeBeats(beats).value_or(0);
                if (cell.length == 0 || !beats.empty()) {
                    complain(place(token) + " has no valid length after the colon; write beats, for example Am:2.");
                    continue;
                }
                s = s.substr(0, colon);
            }
            if (s == "%") {
                cell.kind = Cell::Kind::repeat;
            } else if (s == ".") {
                cell.kind = Cell::Kind::hold;
            } else if (isRest(s)) {
                cell.chord.name = "N.C.";
            } else if (!s.empty() && s.find_first_not_of("1234567") == std::string_view::npos) {
                for (std::size_t i = 0; i < s.size(); ++i)
                    if (auto chord = readChord(s.substr(i, 1), key)) cells.push_back({Cell::Kind::chord, std::move(*chord), cell.length});
                continue;
            } else {
                auto chord = readChord(s, key);
                if (!chord) {
                    complain(place(token) + " is not a chord.");
                    continue;
                }
                cell.chord = std::move(*chord);
            }
            cells.push_back(std::move(cell));
        }
        if (problemCount > problemsBefore) continue;
        if (cells.empty()) {
            complain(barName + " is empty; write % to repeat the bar before it or N.C. for silence.");
            continue;
        }

        const Tick start = out.length();
        const bool repeats = std::any_of(cells.begin(), cells.end(), [](const Cell& c) { return c.kind == Cell::Kind::repeat; });
        if (repeats) {
            if (cells.size() > 1) {
                complain(barName + ": % stands for a whole bar and must be alone in it; use . to let a chord go on.");
            } else if (out.chords.empty()) {
                complain(barName + ": there is no bar before % to repeat.");
            } else {
                const std::size_t count = out.chords.size();
                for (std::size_t i = 0; i < count; ++i) {
                    if (out.chords[i].end() <= lastBar) continue;
                    auto c = out.chords[i];
                    const Tick from = std::max(c.start, lastBar);
                    c.length = c.end() - from;
                    c.start = from - lastBar + start;
                    out.chords.push_back(std::move(c));
                }
                lastBar = start;
            }
            continue;
        }

        std::vector<Tick> lengths;
        for (const auto& c : cells) lengths.push_back(c.length);
        const Tick given = std::accumulate(lengths.begin(), lengths.end(), Tick{0});
        // Without bar lines every chord has the length it asks for, and numbers written together ("6415") a bar each.
        const Tick barSpan = barLines ? barLength : given + std::count(lengths.begin(), lengths.end(), Tick{0}) * barLength;
        const auto starts = shareBar(barSpan, lengths);
        if (starts.empty()) {
            if (given == 0) complain(barName + " has too many chords.");
            else complain(barName + ": the lengths add up to " + beatsText(given) + " beats, a bar has " + beatsText(barSpan) + ".");
            continue;
        }
        if (cells.front().kind == Cell::Kind::hold && out.chords.empty()) {
            complain(barName + ": there is no chord before . to let go on.");
            continue;
        }
        for (std::size_t i = 0; i < cells.size(); ++i) {
            const Tick length = (i + 1 < cells.size() ? starts[i + 1] : barSpan) - starts[i];
            if (cells[i].kind == Cell::Kind::hold) out.chords.back().length += length;
            else out.chords.push_back({std::move(cells[i].chord), start + starts[i], length});
        }
        lastBar = start;
    }

    if (problemCount > 5) problems += " And " + std::to_string(problemCount - 5) + " more.";
    if (problemCount > 0)
        return makeError("invalid_params", problems, "Write chord symbols (Am7, F#m7b5, C/E) or degrees (vi, V7, bVII), one per bar, or separate the bars with |.");
    if (out.chords.size() >= kMaxChords) return makeError("out_of_range", "The progression has more than " + std::to_string(kMaxChords) + " chords.");
    if (out.length() > kMaxLength) return makeError("out_of_range", "The progression is " + beatsText(out.length()) + " beats long; " + beatsText(kMaxLength) + " are the most.");
    return out;
}

std::string printProgression(const Progression& progression) {
    const auto name = [](const ChordSpan& c) { return c.silent() ? std::string("N.C.") : c.chord.name; };
    std::string out;
    const Tick bar = barTicks(progression.meter);
    if (progression.length() % bar != 0) {
        for (const auto& c : progression.chords) out += (out.empty() ? "" : " ") + name(c) + ":" + edit::beatsText(c.length);
        return out;
    }
    for (Tick from = 0; from < progression.length(); from += bar) {
        struct Cell { std::string name; Tick start, length; };
        std::vector<Cell> cells;
        for (const auto& c : progression.chords) {
            const Tick start = std::max(c.start, from), end = std::min(c.end(), from + bar);
            if (start < end) cells.push_back({c.start < from ? "." : name(c), start - from, end - start});
        }
        const auto n = static_cast<Tick>(cells.size());
        bool even = n > 0 && bar % n == 0 && (bar / n) % kTicks16th == 0;
        for (const auto& c : cells) even = even && c.length == bar / n;
        if (!out.empty()) out += " | ";
        for (std::size_t i = 0; i < cells.size(); ++i) {
            if (i > 0) out += ' ';
            out += cells[i].name;
            if (!even) out += ":" + edit::beatsText(cells[i].length);
        }
    }
    return out;
}

// ---------------------------------------------------------------------------------------- voicings
int bassPitch(const Chord& chord, int low) noexcept { return low + mod12((chord.bass >= 0 ? chord.bass : chord.root) - low); }

namespace {

using Voicing = std::vector<int>;

struct ToneSet {
    std::vector<int> pitchClasses;      // with repetitions for doubled notes
    double cost = 0.0;
    std::size_t doubled = 0;            // the last doubling; later ones do not go back, so every combination comes up once
};

// Which notes of the chord to play with a number of voices.
std::vector<ToneSet> chooseTones(const Chord& chord, int voices) {
    std::vector<int> intervals = chord.intervals;
    const auto drop = [&](auto matches) {
        if (static_cast<int>(intervals.size()) <= voices) return;
        const auto it = std::find_if(intervals.begin(), intervals.end(), matches);
        if (it != intervals.end()) intervals.erase(it);
    };
    // The perfect fifth is missed least, then the lower extensions, then the root. Third, seventh and the
    // highest extension make the chord what it is.
    drop([](int i) { return i == 7; });
    for (int k = 0; k < 4; ++k) drop([&](int i) { return i > 12 && i != intervals.back(); });
    drop([](int i) { return i == 0; });
    while (static_cast<int>(intervals.size()) > voices) intervals.pop_back();

    // The root is doubled first, then the fifth, and the third only if need be.
    std::vector<std::pair<int, double>> doublings{{0, 0.0}};
    if (std::find(chord.intervals.begin(), chord.intervals.end(), 7) != chord.intervals.end()) doublings.push_back({7, 1.0});
    if (chord.intervals.size() > 1 && chord.intervals[1] < 7) doublings.push_back({chord.intervals[1], 3.0});
    std::vector<ToneSet> sets(1);
    for (const int i : intervals) sets.front().pitchClasses.push_back(mod12(chord.root + i));
    while (static_cast<int>(sets.front().pitchClasses.size()) < voices) {
        std::vector<ToneSet> larger;
        for (const auto& s : sets)
            for (std::size_t k = s.doubled; k < doublings.size(); ++k) {
                larger.push_back(s);
                larger.back().pitchClasses.push_back(mod12(chord.root + doublings[k].first));
                larger.back().cost += doublings[k].second;
                larger.back().doubled = k;
            }
        sets = std::move(larger);
    }
    return sets;
}

// How well a chord sounds by itself, lower is better.
double soundCost(const Voicing& v, const Chord& chord, const VoicingOptions& options) {
    double cost = 0.35 * std::abs(static_cast<double>(v.front() + v.back()) * 0.5 - 0.5 * (options.low + options.high));
    for (std::size_t i = 0; i + 1 < v.size(); ++i) {
        const int gap = v[i + 1] - v[i];
        if (gap == 1) cost += 5.0;
        if (gap == 2) cost += 1.5;
        if (gap <= 2 && i + 2 < v.size() && v[i + 2] - v[i + 1] <= 2) cost += 6.0;     // three notes in a clump
        if (gap > 12) cost += 6.0;
        else if (gap > 9) cost += 2.0;
        if (v[i] < 48 && gap < 5) cost += 8.0;                                          // muddy below C3
    }
    const int span = v.back() - v.front();
    if (options.open) cost += span < 13 ? 1.5 * (13 - span) : span > 19 ? span - 19 : 0;
    else cost += span > 12 ? 1.5 * (span - 12) : 0;
    const int lowest = mod12(v.front());
    if (chord.bass >= 0) cost += lowest == chord.bass ? 0.0 : 40.0;
    else cost += lowest == chord.root ? 0.0 : lowest == mod12(chord.root + 7) ? 2.0 : 1.0;
    return cost;
}

// How far the voices move between two chords.
double moveCost(const Voicing& a, const Voicing& b) {
    double cost = 0.0;
    if (a.size() == b.size()) {
        for (std::size_t i = 0; i < a.size(); ++i) {
            const int distance = std::abs(a[i] - b[i]);
            cost += distance + 2.0 * std::max(0, distance - 4) + (i + 1 == a.size() ? 0.25 * distance : 0.0);
        }
        return cost;
    }
    const auto nearest = [](int pitch, const Voicing& v) {
        int best = 127;
        for (const int p : v) best = std::min(best, std::abs(p - pitch));
        return best;
    };
    for (const int p : a) cost += 0.6 * nearest(p, b);
    for (const int p : b) cost += 0.6 * nearest(p, a);
    return cost;
}

int voiceCount(const Chord& chord, const VoicingOptions& options) noexcept {
    return options.voices > 0 ? std::clamp(options.voices, 2, 6) : std::clamp(static_cast<int>(chord.intervals.size()), 3, 4);
}

std::vector<Voicing> candidates(const Chord& chord, const VoicingOptions& options) {
    std::vector<std::pair<double, Voicing>> found;
    // Where the chord has too few notes in the range, it gets by with fewer voices; three are always found, if need
    // be outside the range.
    int voices = voiceCount(chord, options), extra = 0;
    for (;; voices > 3 ? --voices : extra += 2) {
        const int low = std::max(0, options.low - extra), high = std::min(127, options.high + extra);
        // Two octaves and a third are enough for any chord, except where few notes are doubled many times. Wider ones never
        // win, but in a wide range there would be millions of them.
        const int names = std::min(voices, static_cast<int>(chord.intervals.size())), widest = std::max(28, 12 * ((voices + names - 1) / names));
        for (const auto& set : chooseTones(chord, voices)) {
            std::vector<int> tones = set.pitchClasses;
            // A slash bass that is not part of the chord is an extra voice at the bottom.
            if (chord.bass >= 0 && std::find(tones.begin(), tones.end(), chord.bass) == tones.end()) tones.push_back(chord.bass);
            std::vector<Voicing> partial{{}};
            for (const int pc : tones) {
                std::vector<Voicing> next;
                for (const auto& v : partial)
                    for (int p = low + mod12(pc - low); p <= high; p += 12) {
                        // Octaves go in from low to high, so that every voicing is found once.
                        const auto fits = [&](int other) { return std::abs(other - p) <= widest && (other < p || (other - p) % 12 != 0); };
                        if (!std::all_of(v.begin(), v.end(), fits)) continue;
                        next.push_back(v);
                        next.back().push_back(p);
                    }
                partial = std::move(next);
            }
            for (auto& v : partial) {
                std::sort(v.begin(), v.end());
                found.emplace_back(set.cost + soundCost(v, chord, options), std::move(v));
            }
        }
        if (!found.empty() || extra > 48) break;
    }
    std::sort(found.begin(), found.end());
    std::vector<Voicing> out;
    for (auto& [cost, v] : found) {
        if (out.size() == 40) break;
        if (out.empty() || out.back() != v) out.push_back(std::move(v));
    }
    return out;
}

Voicing rootPosition(const Chord& chord, const VoicingOptions& options) {
    const auto tones = chooseTones(chord, voiceCount(chord, options)).front().pitchClasses;
    Voicing v;
    int p = std::clamp(options.low, 0, 115);
    if (chord.bass >= 0 && chord.bass != tones.front()) v.push_back(p = p + mod12(chord.bass - p));
    for (const int pc : tones) {
        p = v.empty() ? p + mod12(pc - p) : p + 1 + mod12(pc - p - 1);
        if (p > 127) break;
        if (mod12(p) != chord.bass || v.empty()) v.push_back(p);
    }
    if (options.open && v.size() >= 3 && v[1] + 12 <= 127) v[1] += 12;
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    return v;
}

}  // namespace

std::vector<std::vector<int>> voiceChords(const Progression& progression, const VoicingOptions& given) {
    VoicingOptions options = given;
    options.low = std::clamp(options.low, 0, 115);
    options.high = std::clamp(options.high, options.low + 12, 127);
    std::vector<Voicing> out(progression.chords.size());
    std::vector<std::size_t> sounding;
    for (std::size_t i = 0; i < out.size(); ++i)
        if (!progression.chords[i].silent()) sounding.push_back(i);
    if (sounding.empty()) return out;
    if (!options.smooth) {
        for (const auto i : sounding) out[i] = rootPosition(progression.chords[i].chord, options);
        return out;
    }

    // Shortest path through all possible voicings. When the progression loops, the way back to the first chord
    // counts as well, so the path is searched once for every way to begin.
    const std::size_t n = sounding.size();
    std::vector<std::vector<Voicing>> layers(n);
    std::vector<std::vector<double>> sound(n);
    for (std::size_t i = 0; i < n; ++i) {
        const auto& chord = progression.chords[sounding[i]].chord;
        layers[i] = candidates(chord, options);
        if (layers[i].empty()) layers[i].push_back(rootPosition(chord, options));
        for (const auto& v : layers[i]) sound[i].push_back(soundCost(v, chord, options));
    }
    std::vector<std::vector<double>> move(n);       // move[i]: from layer i - 1 to layer i, [from * size + to]; move[0] closes the loop
    const bool loop = options.loop && n > 1;
    for (std::size_t i = loop ? 0 : 1; i < n; ++i) {
        const auto& from = layers[(i + n - 1) % n];
        for (const auto& a : from)
            for (const auto& b : layers[i]) move[i].push_back(moveCost(a, b));
    }

    double best = std::numeric_limits<double>::max();
    std::vector<std::size_t> bestPath;
    const std::size_t beginnings = loop ? layers[0].size() : 1;
    for (std::size_t begin = 0; begin < beginnings; ++begin) {
        std::vector<double> cost = sound[0];
        if (loop)
            for (std::size_t k = 0; k < cost.size(); ++k)
                if (k != begin) cost[k] = std::numeric_limits<double>::max() / 4.0;
        std::vector<std::vector<std::size_t>> previous(n);
        for (std::size_t i = 1; i < n; ++i) {
            const std::size_t width = layers[i].size();
            std::vector<double> next(width, std::numeric_limits<double>::max());
            previous[i].resize(width);
            for (std::size_t from = 0; from < cost.size(); ++from)
                for (std::size_t to = 0; to < width; ++to)
                    if (const double c = cost[from] + move[i][from * width + to] + sound[i][to]; c < next[to]) {
                        next[to] = c;
                        previous[i][to] = from;
                    }
            cost = std::move(next);
        }
        if (loop)
            for (std::size_t from = 0; from < cost.size(); ++from) cost[from] += move[0][from * layers[0].size() + begin];
        const auto last = static_cast<std::size_t>(std::min_element(cost.begin(), cost.end()) - cost.begin());
        if (cost[last] >= best) continue;
        best = cost[last];
        bestPath.assign(n, last);
        for (std::size_t i = n - 1; i > 0; --i) bestPath[i - 1] = previous[i][bestPath[i]];
    }
    for (std::size_t i = 0; i < n; ++i) out[sounding[i]] = layers[i][bestPath[i]];
    return out;
}

// ------------------------------------------------------------------------------------- recognition
namespace {

struct Recognised {
    Chord chord;
    double score = 0.0;
};

std::optional<Recognised> recognise(const std::vector<Note>& notes, Tick from, Tick to, const Key& key) {
    std::array<double, 12> weight{};
    double total = 0.0;
    int lowest = 128;
    for (const auto& n : notes) {
        const Tick sounding = std::min(n.end(), to) - std::max(n.start, from);
        if (n.muted || sounding <= 0) continue;
        // Long notes and notes on the beat carry the harmony.
        const double w = static_cast<double>(sounding) * (floorMod(n.start, kTicksPerBeat) == 0 || n.start < from ? 1.25 : 1.0);
        weight[static_cast<std::size_t>(n.pitch % 12)] += w;
        total += w;
        if (sounding * 8 >= to - from) lowest = std::min<int>(lowest, n.pitch);
    }
    if (total <= 0.0) return std::nullopt;

    struct Shape { const char* suffix; std::vector<int> intervals; double rarity; };
    static const std::vector<Shape> shapes = {
        {"", {0, 4, 7}, 0.0}, {"m", {0, 3, 7}, 0.0}, {"7", {0, 4, 7, 10}, 0.05}, {"maj7", {0, 4, 7, 11}, 0.05}, {"m7", {0, 3, 7, 10}, 0.05},
        {"sus4", {0, 5, 7}, 0.12}, {"sus2", {0, 2, 7}, 0.14}, {"dim", {0, 3, 6}, 0.1}, {"m7b5", {0, 3, 6, 10}, 0.1}, {"dim7", {0, 3, 6, 9}, 0.15},
        {"aug", {0, 4, 8}, 0.15}, {"5", {0, 7}, 0.2}, {"6", {0, 4, 7, 9}, 0.12}, {"m6", {0, 3, 7, 9}, 0.14}, {"add9", {0, 2, 4, 7}, 0.12},
        {"m(add9)", {0, 2, 3, 7}, 0.14}, {"9", {0, 2, 4, 7, 10}, 0.12}, {"maj9", {0, 2, 4, 7, 11}, 0.12}, {"m9", {0, 2, 3, 7, 10}, 0.12}, {"7sus4", {0, 5, 7, 10}, 0.15}};
    std::optional<Recognised> best;
    for (int root = 0; root < 12; ++root) {
        if (weight[static_cast<std::size_t>(root)] <= 0.0) continue;
        for (const auto& shape : shapes) {
            double inside = 0.0;
            int missing = 0;
            for (const int i : shape.intervals) {
                const double w = weight[static_cast<std::size_t>((root + i) % 12)];
                inside += w;
                // A sixth or ninth that only passes by does not make another chord.
                const bool basic = i == 0 || i == 3 || i == 4 || i == 7;
                missing += w < (basic ? 0.04 : 0.1) * total ? 1 : 0;
            }
            // Two notes only make a chord when it consists of nothing else.
            if (static_cast<int>(shape.intervals.size()) - missing < std::min<int>(3, static_cast<int>(shape.intervals.size()))) continue;
            double score = (2.0 * inside - total) / total - 0.2 * missing - shape.rarity;
            if (lowest < 128 && lowest % 12 == root) score += 0.15;
            if (best && score <= best->score + 1.0e-9) continue;
            std::string name = spellPitchClass(root, key) + shape.suffix;
            const bool inverted = lowest < 128 && lowest % 12 != root && std::find(shape.intervals.begin(), shape.intervals.end(), mod12(lowest - root)) != shape.intervals.end();
            if (inverted) name += "/" + spellPitchClass(lowest, key);
            if (auto chord = parseChord(name)) best = Recognised{std::move(*chord), score};
        }
    }
    return best && best->score >= 0.45 ? best : std::nullopt;
}

}  // namespace

std::optional<Chord> recogniseChord(const std::vector<Note>& notes, Tick from, Tick to, const Key& key) {
    auto found = recognise(notes, from, to, key);
    return found ? std::optional<Chord>(std::move(found->chord)) : std::nullopt;
}

Progression recogniseProgression(const std::vector<Note>& notes, Tick length, const Key& key, const Meter& meter) {
    Progression out;
    out.meter = meter;
    const Tick bar = barTicks(meter);
    const auto append = [&](std::optional<Recognised> found, Tick from, Tick to) {
        const bool empty = std::none_of(notes.begin(), notes.end(), [&](const Note& n) { return !n.muted && n.start < to && n.end() > from; });
        Chord chord;
        if (found) chord = std::move(found->chord);
        else if (!empty && !out.chords.empty()) chord = out.chords.back().chord;
        if (chord.intervals.empty()) chord.name = "N.C.";
        out.chords.push_back({std::move(chord), from, to - from});
    };
    for (Tick from = 0; from < length; from += bar) {
        const Tick to = std::min(length, from + bar), middle = from + bar / 2;
        auto whole = recognise(notes, from, to, key);
        if (middle < to) {
            auto first = recognise(notes, from, middle, key), second = recognise(notes, middle, to, key);
            // Two halves with roots of their own, each at least as clear as the bar as a whole.
            const bool changes = first && second && first->chord.root != second->chord.root && std::min(first->score, second->score) >= std::max(0.8, whole ? whole->score - 0.1 : 0.0);
            if (changes) {
                append(std::move(first), from, middle);
                append(std::move(second), middle, to);
                continue;
            }
        }
        append(std::move(whole), from, to);
    }
    return out;
}

}  // namespace bitlody::music
