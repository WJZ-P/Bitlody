#include "core/Music.h"

#include <cctype>

namespace bitlody {

namespace {

const char* const kSharps[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
const char* const kFlats[12] = {"C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B"};

// Reads a letter and accidentals from the front of `s`. Accepts # b x(double sharp) and the Unicode signs.
std::optional<int> takePitchClass(std::string_view& s) {
    if (s.empty()) return std::nullopt;
    static constexpr int base[7] = {9, 11, 0, 2, 4, 5, 7};   // A..G
    const char letter = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    if (letter < 'A' || letter > 'G') return std::nullopt;
    int pc = base[letter - 'A'];
    s.remove_prefix(1);
    for (;;) {
        if (!s.empty() && s[0] == '#') { ++pc; s.remove_prefix(1); }
        else if (!s.empty() && s[0] == 'b') { --pc; s.remove_prefix(1); }
        else if (s.substr(0, 3) == "\xE2\x99\xAF") { ++pc; s.remove_prefix(3); }   // ♯
        else if (s.substr(0, 3) == "\xE2\x99\xAD") { --pc; s.remove_prefix(3); }   // ♭
        else break;
    }
    return static_cast<int>(floorMod(pc, 12));
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (auto& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool take(std::string_view& s, std::string_view prefix) {
    if (s.substr(0, prefix.size()) != prefix) return false;
    s.remove_prefix(prefix.size());
    return true;
}

}  // namespace

std::string pitchClassName(int pc, bool flats) { return (flats ? kFlats : kSharps)[floorMod(pc, 12)]; }

std::string noteName(int pitch, bool flats) { return pitchClassName(pitch, flats) + std::to_string(floorDiv(pitch, 12) - 1); }

std::optional<int> parsePitchClass(std::string_view s) {
    const auto pc = takePitchClass(s);
    return s.empty() ? pc : std::nullopt;
}

std::optional<int> parseNoteName(std::string_view s) {
    int number = 0;
    const auto whole = [&](std::string_view t) {
        const auto r = std::from_chars(t.data(), t.data() + t.size(), number);
        return !t.empty() && r.ec == std::errc() && r.ptr == t.data() + t.size();
    };
    if (whole(s)) return number >= 0 && number <= 127 ? std::optional<int>(number) : std::nullopt;

    // Octave numbers belong to the letter, so "B#3" is C4 and "Cb4" is B3.
    if (s.empty()) return std::nullopt;
    std::string_view rest = s;
    std::string_view letterOnly = s.substr(0, 1);
    const auto natural = takePitchClass(letterOnly);
    const auto pc = takePitchClass(rest);
    if (!natural || !pc || !whole(rest)) return std::nullopt;
    int alteration = *pc - *natural;
    if (alteration > 6) alteration -= 12;
    if (alteration < -6) alteration += 12;
    const int pitch = (number + 1) * 12 + *natural + alteration;
    return pitch >= 0 && pitch <= 127 ? std::optional<int>(pitch) : std::nullopt;
}

// ------------------------------------------------------------------------------------------ scales
const std::vector<ScaleDef>& allScales() {
    static const std::vector<ScaleDef> scales = {
        {"major", "Major", "大调", {0, 2, 4, 5, 7, 9, 11}},
        {"minor", "Natural minor", "自然小调", {0, 2, 3, 5, 7, 8, 10}},
        {"harmonic_minor", "Harmonic minor", "和声小调", {0, 2, 3, 5, 7, 8, 11}},
        {"melodic_minor", "Melodic minor", "旋律小调", {0, 2, 3, 5, 7, 9, 11}},
        {"dorian", "Dorian", "多利亚", {0, 2, 3, 5, 7, 9, 10}},
        {"phrygian", "Phrygian", "弗里吉亚", {0, 1, 3, 5, 7, 8, 10}},
        {"lydian", "Lydian", "利底亚", {0, 2, 4, 6, 7, 9, 11}},
        {"mixolydian", "Mixolydian", "混合利底亚", {0, 2, 4, 5, 7, 9, 10}},
        {"locrian", "Locrian", "洛克里亚", {0, 1, 3, 5, 6, 8, 10}},
        {"major_pentatonic", "Major pentatonic", "大调五声", {0, 2, 4, 7, 9}},
        {"minor_pentatonic", "Minor pentatonic", "小调五声", {0, 3, 5, 7, 10}},
        {"blues", "Blues", "布鲁斯", {0, 3, 5, 6, 7, 10}},
        {"phrygian_dominant", "Phrygian dominant", "弗里吉亚属音", {0, 1, 4, 5, 7, 8, 10}},
        {"double_harmonic", "Double harmonic", "双和声", {0, 1, 4, 5, 7, 8, 11}},
        {"hungarian_minor", "Hungarian minor", "匈牙利小调", {0, 2, 3, 6, 7, 8, 11}},
        {"hirajoshi", "Hirajoshi", "平调子", {0, 2, 3, 7, 8}},
        {"in_sen", "In-sen", "阴旋", {0, 1, 5, 7, 10}},
        {"iwato", "Iwato", "岩户", {0, 1, 5, 6, 10}},
        {"yo", "Yo", "阳旋", {0, 2, 5, 7, 9}},
        {"ryukyu", "Ryukyu", "琉球", {0, 4, 5, 7, 11}},
        {"whole_tone", "Whole tone", "全音", {0, 2, 4, 6, 8, 10}},
        {"diminished", "Diminished (whole-half)", "减音阶", {0, 2, 3, 5, 6, 8, 9, 11}},
        {"chromatic", "Chromatic", "半音阶", {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}},
    };
    return scales;
}

const ScaleDef* findScale(std::string_view id) noexcept {
    std::string key = lower(id);
    for (auto& c : key)
        if (c == ' ' || c == '-') c = '_';
    static const std::pair<const char*, const char*> aliases[] = {
        {"maj", "major"}, {"ionian", "major"}, {"min", "minor"}, {"aeolian", "minor"}, {"natural_minor", "minor"},
        {"pentatonic", "major_pentatonic"}, {"pentatonic_major", "major_pentatonic"}, {"pentatonic_minor", "minor_pentatonic"},
        {"insen", "in_sen"}, {"byzantine", "double_harmonic"}, {"okinawan", "ryukyu"}};
    for (const auto& [alias, target] : aliases)
        if (key == alias) key = target;
    for (const auto& s : allScales())
        if (key == s.id) return &s;
    return nullptr;
}

bool inScale(int pitch, int root, std::string_view scale) noexcept {
    const auto* s = findScale(scale);
    if (!s) return true;
    const int degree = static_cast<int>(floorMod(pitch - root, 12));
    return std::find(s->steps.begin(), s->steps.end(), degree) != s->steps.end();
}

int snapToScale(int pitch, int root, std::string_view scale) noexcept {
    for (int d = 0; d < 12; ++d) {
        if (pitch - d >= 0 && inScale(pitch - d, root, scale)) return pitch - d;
        if (pitch + d <= 127 && inScale(pitch + d, root, scale)) return pitch + d;
    }
    return pitch;
}

int stepInScale(int pitch, int steps, int root, std::string_view scale) noexcept {
    const auto* s = findScale(scale);
    if (!s) return std::clamp(pitch + steps, 0, 127);
    const int snapped = snapToScale(pitch, root, scale);
    const int rel = snapped - root;
    const int n = static_cast<int>(s->steps.size());
    const auto it = std::find(s->steps.begin(), s->steps.end(), static_cast<int>(floorMod(rel, 12)));
    const Tick index = floorDiv(rel, 12) * n + (it - s->steps.begin()) + steps;
    const int result = root + static_cast<int>(floorDiv(index, n)) * 12 + s->steps[static_cast<std::size_t>(floorMod(index, n))];
    return std::clamp(result, 0, 127);
}

// ------------------------------------------------------------------------------------------ chords
std::optional<Chord> parseChord(std::string_view text) {
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
    std::string_view s = text;
    const auto root = takePitchClass(s);
    if (!root) return std::nullopt;

    Chord c;
    c.root = *root;
    // Slash bass: the part after the last '/', unless it is "6/9".
    if (const auto slash = s.rfind('/'); slash != std::string_view::npos) {
        std::string_view bass = s.substr(slash + 1);
        if (const auto b = takePitchClass(bass); b && bass.empty()) {
            c.bass = *b;
            s = s.substr(0, slash);
        }
    }

    int third = 4, fifth = 7, seventh = 0;   // 0 = absent
    std::vector<int> extra;
    bool majorSeventh = false;
    std::string q;
    for (const char ch : s)
        if (ch != '(' && ch != ')' && ch != ' ' && ch != ',') q += ch;
    std::string_view r = q;

    if (take(r, "maj") || take(r, "Maj") || take(r, "\xCE\x94") || (r.substr(0, 1) == "M" && take(r, "M"))) majorSeventh = true;
    else if (take(r, "min") || take(r, "mi") || (r.substr(0, 3) != "maj" && take(r, "m")) || take(r, "-")) {
        third = 3;
        if (take(r, "maj") || take(r, "Maj") || take(r, "M")) majorSeventh = true;
    } else if (take(r, "dim") || take(r, "\xC2\xB0") || take(r, "o")) {
        third = 3; fifth = 6;
        if (take(r, "7")) seventh = 9;
    } else if (take(r, "\xC3\xB8")) {
        third = 3; fifth = 6; seventh = 10;
        take(r, "7");
    } else if (take(r, "aug") || take(r, "+")) {
        fifth = 8;
    }

    bool sixth = false;
    while (!r.empty()) {
        if (take(r, "sus2")) third = 2;
        else if (take(r, "sus4") || take(r, "sus")) third = 5;
        else if (take(r, "add9") || take(r, "add2")) extra.push_back(14);
        else if (take(r, "add11") || take(r, "add4")) extra.push_back(17);
        else if (take(r, "add13") || take(r, "add6")) extra.push_back(21);
        else if (take(r, "b5") || take(r, "-5")) fifth = 6;
        else if (take(r, "#5") || take(r, "+5")) fifth = 8;
        else if (take(r, "b9")) extra.push_back(13);
        else if (take(r, "#9")) extra.push_back(15);
        else if (take(r, "#11")) extra.push_back(18);
        else if (take(r, "b13")) extra.push_back(20);
        else if (take(r, "6/9") || take(r, "69")) { sixth = true; extra.push_back(14); }
        else if (take(r, "13")) { seventh = majorSeventh ? 11 : 10; extra.push_back(14); extra.push_back(21); }
        else if (take(r, "11")) { seventh = majorSeventh ? 11 : 10; extra.push_back(14); extra.push_back(17); }
        else if (take(r, "9")) { seventh = majorSeventh ? 11 : 10; extra.push_back(14); }
        else if (take(r, "7")) seventh = majorSeventh ? 11 : 10;
        else if (take(r, "6")) sixth = true;
        else if (take(r, "5")) third = 0;   // power chord
        else if (take(r, "alt")) { seventh = 10; fifth = 6; extra.push_back(13); extra.push_back(15); }
        else return std::nullopt;
    }

    c.intervals.push_back(0);
    if (third != 0) c.intervals.push_back(third);
    c.intervals.push_back(fifth);
    if (sixth) c.intervals.push_back(9);
    if (seventh != 0) c.intervals.push_back(seventh);
    for (const int e : extra) c.intervals.push_back(e);
    std::sort(c.intervals.begin(), c.intervals.end());
    c.intervals.erase(std::unique(c.intervals.begin(), c.intervals.end()), c.intervals.end());
    c.name = std::string(text);
    return c;
}

std::string detectChord(const std::vector<int>& pitches, bool flats) {
    if (pitches.empty()) return {};
    const int lowest = *std::min_element(pitches.begin(), pitches.end());
    int mask = 0;
    for (const int p : pitches) mask |= 1 << floorMod(p, 12);

    struct Shape { const char* suffix; std::vector<int> pcs; int rank; };
    static const std::vector<Shape> shapes = {
        {"", {0, 4, 7}, 0}, {"m", {0, 3, 7}, 0}, {"7", {0, 4, 7, 10}, 1}, {"maj7", {0, 4, 7, 11}, 1}, {"m7", {0, 3, 7, 10}, 1},
        {"dim", {0, 3, 6}, 2}, {"aug", {0, 4, 8}, 3}, {"sus4", {0, 5, 7}, 3}, {"sus2", {0, 2, 7}, 3}, {"m7b5", {0, 3, 6, 10}, 2},
        {"dim7", {0, 3, 6, 9}, 3}, {"mmaj7", {0, 3, 7, 11}, 3}, {"6", {0, 4, 7, 9}, 3}, {"m6", {0, 3, 7, 9}, 3}, {"add9", {0, 2, 4, 7}, 3},
        {"madd9", {0, 2, 3, 7}, 3}, {"9", {0, 2, 4, 7, 10}, 2}, {"maj9", {0, 2, 4, 7, 11}, 2}, {"m9", {0, 2, 3, 7, 10}, 2}, {"7sus4", {0, 5, 7, 10}, 3},
        {"5", {0, 7}, 4}};
    std::string best;
    int bestScore = 1000;
    for (int root = 0; root < 12; ++root) {
        if (!(mask & (1 << root))) continue;
        for (const auto& s : shapes) {
            int m = 0;
            for (const int pc : s.pcs) m |= 1 << ((root + pc) % 12);
            if (m != mask) continue;
            const int score = s.rank * 2 + (root == floorMod(lowest, 12) ? 0 : 3);
            if (score >= bestScore) continue;
            bestScore = score;
            best = pitchClassName(root, flats) + s.suffix;
            if (root != floorMod(lowest, 12)) best += "/" + pitchClassName(lowest, flats);
        }
    }
    return best;
}

}  // namespace bitlody
