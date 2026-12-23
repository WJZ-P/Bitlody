#include "music/NoteText.h"

#include "core/Edit.h"
#include "music/Drums.h"
#include "music/Harmony.h"
#include "music/NoteTextDetail.h"
#include "music/Rhythm.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <map>
#include <optional>
#include <utility>

namespace bitlody::music {

using namespace detail;

namespace {

constexpr int kLastBar = 99999;                                 // of a song
constexpr std::size_t kMostBars = 4096, kMostTokens = 200000, kMostNotes = 100000, kMostProblems = 8;
constexpr std::string_view kDrumSigns = "Xxg123456789oO-._";

bool isSpace(char c) noexcept { return c == ' ' || c == '\t' || c == '\r'; }
bool isDigit(char c) noexcept { return c >= '0' && c <= '9'; }

std::string_view trimmed(std::string_view s) noexcept {
    while (!s.empty() && isSpace(s.front())) s.remove_prefix(1);
    while (!s.empty() && isSpace(s.back())) s.remove_suffix(1);
    return s;
}

std::string inQuotes(std::string_view s) { return "\"" + std::string(s) + "\""; }

// A pitch such as "F#3", "C-1" or "60". Longer numbers are none, whatever they would add up to.
std::optional<int> pitchNamed(std::string_view s) { return std::count_if(s.begin(), s.end(), isDigit) <= 3 ? parseNoteName(s) : std::nullopt; }

// A whole number from the front of the text, up to a limit.
std::optional<int> takeNumber(std::string_view& s, int largest) noexcept {
    int value = 0;
    std::size_t i = 0;
    for (; i < s.size() && isDigit(s[i]); ++i) {
        value = value * 10 + (s[i] - '0');
        if (value > largest) return std::nullopt;
    }
    if (i == 0) return std::nullopt;
    s.remove_prefix(i);
    return value;
}

// Input methods for Chinese and word processors replace some of the signs. Each becomes one ASCII character, so that
// columns stay the same.
std::string withPlainSigns(std::string_view text) {
    static constexpr std::pair<std::string_view, char> signs[] = {
        {"\xEF\xBC\x9A", ':'}, {"\xEF\xBD\x9C", '|'}, {"\xEF\xBC\x8C", ','}, {"\xEF\xBC\x81", '!'}, {"\xEF\xBC\x9F", '?'}, {"\xEF\xBC\x8B", '+'}, {"\xEF\xBC\x85", '%'},
        {"\xE3\x80\x80", ' '}, {"\xC2\xA0", ' '}, {"\xEF\xBB\xBF", ' '}, {"\xE2\x80\x93", '-'}, {"\xE2\x80\x94", '-'}, {"\xE2\x88\x92", '-'}, {"\xEF\xBC\x8D", '-'}};
    std::string out;
    out.reserve(text.size());
    while (!text.empty()) {
        const auto sign = std::find_if(std::begin(signs), std::end(signs), [&](const auto& s) { return text.substr(0, s.first.size()) == s.first; });
        out += sign != std::end(signs) ? sign->second : text.front();
        text.remove_prefix(sign != std::end(signs) ? sign->first.size() : 1);
    }
    return out;
}

// The part of a line before "//".
std::string_view withoutComment(std::string_view line) noexcept { return trimmed(line.substr(0, line.find("//"))); }

// Lines that hold no notes: empty ones, comments, and what AIs like to put around a text.
bool saysNothing(std::string_view line) noexcept {
    line = withoutComment(line);
    return line.empty() || line.substr(0, 3) == "```" || line.substr(0, 2) == "# ";
}

std::optional<std::string_view> trackHeader(std::string_view line) noexcept {
    line = withoutComment(line);
    if (line.size() < 2 || line.front() != '[' || line.find(']') != line.size() - 1) return std::nullopt;
    return trimmed(line.substr(1, line.size() - 2));
}

struct Sound {
    int pitch = 0;
    bool drum = false;                          // rings for a sixteenth at most
    std::optional<Level> level;
    int chance = 100;
    bool muted = false;
};

struct Token {
    enum class Kind { rest, hold, sounds, chord, group } kind = Kind::rest;
    std::string_view text;
    std::int64_t steps = 0;                     // in millionths; 0 = not written, which means one step
    std::vector<Sound> sounds;                  // a chord symbol has a single one that carries its marks
    Chord chord;
    std::vector<Token> inner;
};
using Tokens = std::vector<Token>;

struct Voice {
    std::string name;
    int pitch = -1;                             // of a drum line
    bool chords = false;
    std::optional<Tick> step;
    Level level = usualLevel(kUsualVelocity);
    int bar = 0;                                // the bar being read, for messages; 0 = none

    std::vector<std::size_t> ringing;           // notes that "_" makes longer: entries, or chords of a chord line
    std::vector<std::size_t> carried;           // entries that rang at the end of the line before, if it was the same voice
    bool begun = false;                         // a note or rest has been read; until then "_" speaks of a note from before
    bool beforeClip = false;                    // reported once
    std::vector<int> drums;                     // that sound on a drum line: its own, and others called by name or "o"
    std::vector<ChordSpan> progression;         // of a chord line, voiced when it is complete
    std::vector<Sound> progressionMarks;
};

class Reader {
public:
    Reader(const NotePlace& place, int firstLine) : place_(place), lineNumber_(firstLine - 1) {}

    Result<NoteText> read(std::string_view text) {
        const std::string plain = withPlainSigns(text);
        std::string_view rest = plain;
        while (!rest.empty()) {
            const auto end = std::min(rest.find('\n'), rest.size());
            ++lineNumber_;
            readLine(rest.substr(0, end));
            rest.remove_prefix(std::min(end + 1, rest.size()));
        }
        if (problemCount_ == 0 && voices_ == 0) problem("the text contains no notes; write for example: bass/8: A1 A1 A2 A1 G1 A1 C2 C2");
        if (promisedBars_ && problemCount_ == 0 && lastBar_ - firstBar_ + 1 != *promisedBars_)
            problem("the text has " + std::to_string(lastBar_ - firstBar_ + 1) + " bars, not " + std::to_string(*promisedBars_) + " as \"bars:\" says");
        if (problemCount_ == 0) return finish();

        std::string all;
        const std::size_t listed = std::min(problems_.size(), kMostProblems);
        for (std::size_t i = 0; i < listed; ++i) all += (i > 0 ? "\n" : "") + problems_[i].text;
        if (problemCount_ > listed) all += "\nand " + std::to_string(problemCount_ - listed) + " more";
        return makeError("invalid_params", all, "Correct these places and send the text again.");
    }

private:
    struct Entry {
        Note note;
        NoteText::Slack slack;
        bool drum = false;
    };

    // ------------------------------------------------------------------------------------ messages
    // Two of each line are enough to see what is wrong with it. The others are only counted.
    bool worthTelling() const noexcept { return problems_.size() < 2 || problems_[problems_.size() - 2].line != lineNumber_; }
    void problem(const std::string& what) {
        ++problemCount_;
        if (worthTelling()) problems_.push_back({lineNumber_, what});
    }
    std::string here(const Voice& voice) const {
        std::string s = "line " + std::to_string(lineNumber_);
        if (!voice.name.empty()) s += " (" + voice.name + ")";
        if (voice.bar > 0) s += ", bar " + std::to_string(voice.bar);
        return s;
    }
    void problemAt(const Voice& voice, std::string_view text, const std::string& what) {
        if (!worthTelling()) {
            ++problemCount_;
            return;
        }
        int column = 1;
        for (const char* c = line_.data(); c < text.data(); ++c) column += (static_cast<unsigned char>(*c) & 0xC0) != 0x80 ? 1 : 0;
        problem(here(voice) + ", column " + std::to_string(column) + ": " + inQuotes(shortened(text, 60)) + " " + what);
    }
    static std::string shortened(std::string_view text, std::size_t most) {
        if (text.size() <= most) return std::string(text);
        std::size_t end = most - 3;
        while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) --end;        // not inside a character
        return std::string(text.substr(0, end)) + "...";
    }

    // --------------------------------------------------------------------------------------- lines
    void readLine(std::string_view line) {
        line_ = line;
        if (saysNothing(line)) return;
        line = withoutComment(line);
        if (const auto name = trackHeader(line)) {
            problem("line " + std::to_string(lineNumber_) + ": [" + std::string(*name) + "] starts another track, but this text belongs to a single clip");
        } else if (line.front() == '@' || line.front() == '+') {
            readPlaceLine(line);
        } else {
            readVoice(line);
        }
    }

    void readVoice(std::string_view line) {
        Voice voice;
        std::string_view body = line;
        if (const auto colon = line.find(':'); colon != std::string_view::npos && !startsWithNotes(line, colon)) {
            body = line.substr(colon + 1);
            const std::string_view header = trimmed(line.substr(0, colon));
            if (header == "bars") {
                std::string_view number = trimmed(body);
                promisedBars_ = takeNumber(number, kLastBar);
                if (!promisedBars_ || !number.empty()) problemAt(voice, trimmed(body), "is not a number of bars");
                return;
            }
            if (!readHeader(header, body, voice)) return;
        } else if (!startsWithNotes(line, line.size())) {
            problemAt(voice, line, "is not a line of notes; start with a name and a colon, e.g. bass/8: A1 A1 A2 A1");
            return;
        }
        if (voice.bar == 0) voice.bar = place_.tempo.barIndexAt(place_.first) + 1;

        // Bars. "%" repeats the tokens of the bar before, so that a tie in it works again.
        std::vector<Tokens> bars;
        std::vector<std::string_view> texts;
        const int firstBar = voice.bar;
        std::size_t tokens = 0;
        const std::size_t problemsBefore = problemCount_;
        for (const auto cell : cells(body)) {
            voice.bar = firstBar + static_cast<int>(bars.size());
            if (cell.empty()) {
                problem(here(voice) + ": empty; write - for a bar of silence");
                bars.emplace_back();
                texts.push_back(cell);
            } else if (cell.front() == '%') {
                std::string_view count = trimmed(cell.substr(1));
                if (!count.empty() && (count.front() == 'x' || count.front() == 'X' || count.front() == '*')) count.remove_prefix(1);
                const auto times = count.empty() ? std::optional<int>(1) : takeNumber(count, static_cast<int>(kMostBars));
                if (!times || *times == 0 || !count.empty()) problemAt(voice, cell, "is not a repeat; write % or %x3");
                else if (bars.empty()) problemAt(voice, cell, "has no bar before it to repeat");
                else
                    for (int i = 0; i < *times && bars.size() <= kMostBars && tokens <= kMostTokens; ++i) {
                        tokens += countOf(bars.back());
                        bars.push_back(Tokens(bars.back()));
                        texts.push_back(texts.back());
                    }
            } else {
                bars.push_back(readTokens(cell, voice));
                texts.push_back(cell);
                tokens += countOf(bars.back());
            }
            if (bars.size() > kMostBars || tokens > kMostTokens) {
                problem(here(voice) + ": this line is too long; it can have " + std::to_string(kMostBars) + " bars and " + std::to_string(kMostTokens) + " steps at most");
                return;
            }
        }
        if (problemCount_ > problemsBefore) return;
        voice.bar = firstBar;
        if (!voice.step && !voice.chords && !findGrid(bars, voice)) return;

        if (const auto before = tails_.find(voice.name); before != tails_.end() && before->second.nextBar == firstBar) voice.carried = before->second.ringing;
        for (const auto k : voice.carried) entries_[k].slack.mayGoOn = false;
        for (std::size_t i = 0; i < bars.size(); ++i) {
            voice.bar = firstBar + static_cast<int>(i);
            placeBar(bars[i], texts[i], voice);
        }
        if (problemCount_ > problemsBefore) return;
        const int lastBar = voice.bar;
        voice.bar = 0;
        if (voice.chords) voiceProgression(voice);
        remember(voice, firstBar, lastBar);
    }

    // Is this a line without a header? "C4:2 D4 | ..." has a colon, too.
    static bool startsWithNotes(std::string_view line, std::size_t colon) noexcept {
        if (line.front() == '[' || line.front() == '%' || line.front() == '-' || line.front() == '_') return true;
        std::size_t end = 0;
        while (end < line.size() && !isSpace(line[end]) && std::string_view(":|+!?/@").find(line[end]) == std::string_view::npos) ++end;
        if (!pitchNamed(line.substr(0, end)) || isDigit(line.front())) return false;
        if (end < line.size() && (line[end] == '/' || line[end] == '@')) return false;
        return end < colon || (colon + 1 < line.size() && isDigit(line[colon + 1]));
    }

    // "lead/8@3 v90". Everything after the name may come in any order.
    bool readHeader(std::string_view header, std::string_view body, Voice& voice) {
        std::string_view rest = header.substr(std::min(header.find_first_of("/@"), header.size()));
        std::string_view name = trimmed(header.substr(0, header.size() - rest.size()));
        if (rest.empty())
            if (const auto space = name.rfind(' '); space != std::string_view::npos && name.substr(space + 1, 1) == "v" && name.substr(space + 2).find_first_not_of("0123456789") == std::string_view::npos && space + 2 < name.size()) {
                rest = name.substr(space + 1);
                name = trimmed(name.substr(0, space));
            }
        voice.name = std::string(name);
        int firstBar = 0;
        std::optional<Level> usual;
        while (!(rest = trimmed(rest)).empty()) {
            const std::string_view before = rest;
            const char kind = rest.front();
            rest.remove_prefix(1);
            if (kind == '/') {
                std::size_t end = 0;
                while (end < rest.size() && (isDigit(rest[end]) || rest[end] == 't' || rest[end] == 'T')) ++end;
                std::string grid(rest.substr(0, end));
                if (!grid.empty() && grid.back() == 'T') grid.back() = 't';
                const auto found = std::find_if(std::begin(kGrids), std::end(kGrids), [&](const Grid& g) { return grid == g.name; });
                if (found == std::end(kGrids)) {
                    problemAt(voice, before.substr(0, end + 1), "is not a grid; write /4 /8 /16 /32, or /8t /16t for triplets");
                    return false;
                }
                voice.step = found->step;
                rest.remove_prefix(end);
            } else if (kind == '@') {
                const auto bar = takeNumber(rest, kLastBar);
                if (!bar || *bar == 0) {
                    problemAt(voice, before, "is not a bar; write for example @9");
                    return false;
                }
                firstBar = *bar;
            } else if (kind == 'v') {
                const auto velocity = takeNumber(rest, 127);
                if (!velocity || *velocity == 0) {
                    problemAt(voice, before, "is not a velocity; write v1 to v127");
                    return false;
                }
                usual = usualLevel(*velocity);
            } else {
                problemAt(voice, before, "does not belong in front of the colon; write name/grid@bar, e.g. lead/8@3:");
                return false;
            }
        }

        voice.bar = firstBar;
        voice.chords = name.size() >= 5 && std::equal(name.begin(), name.begin() + 5, "chord", [](char a, char b) { return a == b || a == b - 'a' + 'A'; }) && !holdsStacks(body);
        const auto* drum = findDrum(name);
        const auto pitch = pitchNamed(name);
        if (!voice.chords && (drum != nullptr || pitch) && !holdsPitches(body)) voice.pitch = drum != nullptr ? drum->pitch : *pitch;
        if (usual || voice.pitch >= 0) voice.level = usual.value_or(kHitLevel);
        return true;
    }

    // Lines called "bell" or "perc" may play a melody. "g4" does not prove it: that is a ghost note and a level.
    static bool holdsPitches(std::string_view body) noexcept {
        while (!body.empty()) {
            body.remove_prefix(std::min(body.find_first_not_of(" \t|[]+,"), body.size()));
            const auto word = body.substr(0, body.find_first_of(" \t|[]:!?+,"));
            if (!word.empty() && !isDigit(word.front()) && word.find_first_not_of(kDrumSigns) != std::string_view::npos && pitchNamed(word)) return true;
            body.remove_prefix(word.size() + (word.size() < body.size() ? 1 : 0));
        }
        return false;
    }

    // "chords/2: A3+C4+E4 ..." has no symbols to be voiced.
    static bool holdsStacks(std::string_view body) noexcept {
        for (std::size_t i = 1; i + 1 < body.size(); ++i)
            if (body[i] == '+' && isDigit(body[i - 1]) && ((body[i + 1] >= 'A' && body[i + 1] <= 'G') || (body[i + 1] >= 'a' && body[i + 1] <= 'g'))) return true;
        return false;
    }

    static std::vector<std::string_view> cells(std::string_view body) {
        std::vector<std::string_view> out;
        body = trimmed(body);
        while (!body.empty() && body.front() == '|') body = trimmed(body.substr(1));
        while (!body.empty() && body.back() == '|') body = trimmed(body.substr(0, body.size() - 1));
        for (;;) {
            const auto bar = body.find('|');
            out.push_back(trimmed(body.substr(0, bar)));
            if (bar == std::string_view::npos) return out;
            body.remove_prefix(bar + 1);
            if (!body.empty() && body.front() == '|') body.remove_prefix(1);        // "||"
        }
    }

    // -------------------------------------------------------------------------------------- tokens
    Tokens readTokens(std::string_view cell, const Voice& voice) {
        if (voice.pitch >= 0 && cell.find_first_not_of(std::string(kDrumSigns) + " \t") == std::string_view::npos) {
            Tokens out;
            for (std::size_t i = 0; i < cell.size(); ++i)
                if (!isSpace(cell[i])) out.push_back(drumStep(cell.substr(i, 1), voice));
            return out;
        }
        std::string_view rest = cell;
        auto out = readItems(rest, voice, 0);
        if (!rest.empty()) problemAt(voice, rest.substr(0, 1), "closes nothing");
        return out;
    }

    static Token drumStep(std::string_view c, const Voice& voice) {
        Token t;
        t.text = c;
        if (c == "-" || c == ".") return t;
        if (c == "_") {
            t.kind = Token::Kind::hold;
            return t;
        }
        Sound s;
        s.pitch = voice.pitch;
        s.drum = true;
        const char sign = c.front();
        if (sign == 'X') s.level = kAccentLevel;
        else if (sign == 'g') s.level = kGhostLevel;
        else if (isDigit(sign)) s.level = digitLevel(sign - '0');
        else if (sign == 'O') s.level = kAccentLevel;
        if ((sign == 'o' || sign == 'O') && voice.pitch == drum::hat) s.pitch = drum::openHat;
        t.kind = Token::Kind::sounds;
        t.sounds.push_back(s);
        return t;
    }

    // Reads up to the end of the text or an unmatched "]". Skips the rest after a group that is wrong.
    Tokens readItems(std::string_view& rest, const Voice& voice, int depth) {
        Tokens out;
        const auto wrong = [&](std::string_view part, const std::string& what) {
            problemAt(voice, part, what);
            rest = {};
            return out;
        };
        for (;;) {
            while (!rest.empty() && (isSpace(rest.front()) || rest.front() == ',')) rest.remove_prefix(1);
            if (rest.empty() || rest.front() == ']') return out;
            const std::string_view start = rest;
            if (rest.front() == '[') {
                rest.remove_prefix(1);
                if (depth >= 4) return wrong(start.substr(0, 1), "is nested too deeply");
                Token group;
                group.kind = Token::Kind::group;
                const std::size_t problemsBefore = problemCount_;
                group.inner = readItems(rest, voice, depth + 1);
                if (problemCount_ > problemsBefore && rest.empty()) return out;
                if (rest.empty()) return wrong(start.substr(0, 1), "is never closed; write for example [G4 A4 B4]:2");
                rest.remove_prefix(1);
                Sound marks;
                const bool good = readMarks(rest, group.steps, marks);
                group.text = start.substr(0, start.size() - rest.size());
                if (group.inner.empty() || !good) return wrong(group.text, "is not a group; write for example [G4 A4 B4]:2");
                spread(group.inner, marks);
                out.push_back(std::move(group));
                continue;
            }
            const auto end = std::min(rest.find_first_of(" \t\r[]"), rest.size());
            std::string_view word = rest.substr(0, end);
            rest.remove_prefix(end);
            while (!word.empty() && word.back() == ',') word.remove_suffix(1);
            readWord(word, voice, out);
        }
    }

    // Marks of a group count for everything in it that has none of its own.
    static void spread(Tokens& tokens, const Sound& marks) {
        for (auto& t : tokens) {
            for (auto& s : t.sounds) apply(s, marks);
            spread(t.inner, marks);
        }
    }
    static void apply(Sound& s, const Sound& marks) {
        if (!s.level) s.level = marks.level;
        if (s.chance == 100) s.chance = marks.chance;
        s.muted = s.muted || marks.muted;
    }

    // ":3", "!", "?", "v87", "p50" and "m" in any order. False when something else follows a mark, or a number is off.
    static bool readMarks(std::string_view& rest, std::int64_t& steps, Sound& marks) {
        while (!rest.empty()) {
            const char c = rest.front();
            const auto before = rest;
            rest.remove_prefix(1);
            if (c == ':') {
                const auto n = takeDecimal(rest);
                if (!n || *n == 0) return false;
                steps = *n;
            } else if (c == '!') {
                marks.level = kAccentLevel;
            } else if (c == '?') {
                marks.level = kSoftLevel;
            } else if (c == 'v') {
                const auto v = takeNumber(rest, 127);
                if (!v || *v == 0) return false;
                marks.level = numberLevel(*v);
            } else if (c == 'p') {
                const auto p = takeNumber(rest, 100);
                if (!p) return false;
                marks.chance = *p;
            } else if (c == 'm') {
                marks.muted = true;
            } else {
                rest = before;
                return true;
            }
        }
        return true;
    }

    void readWord(std::string_view word, const Voice& voice, Tokens& out) {
        if (word.empty()) return;
        // "x-x-" on a drum line and "--" anywhere are single steps.
        if (word.find_first_not_of(voice.pitch >= 0 ? kDrumSigns : "-_.") == std::string_view::npos) {
            for (std::size_t i = 0; i < word.size(); ++i) out.push_back(drumStep(word.substr(i, 1), voice));
            return;
        }
        Token t;
        t.text = word;
        std::string_view rest = word.substr(1);
        if (std::string_view("-_.rR").find(word.front()) != std::string_view::npos && (rest.empty() || rest.front() == ':')) {
            t.kind = word.front() == '_' ? Token::Kind::hold : Token::Kind::rest;
            Sound marks;
            if (!readMarks(rest, t.steps, marks) || !rest.empty()) problemAt(voice, word, "has no valid length; write for example " + std::string(1, word.front()) + ":2");
            else out.push_back(std::move(t));
            return;
        }
        if (voice.chords) {
            readSymbol(word, voice, out);
            return;
        }

        t.kind = Token::Kind::sounds;
        rest = word;
        for (;;) {
            Sound s;
            const std::string_view one = rest;
            if (!takeSound(rest, voice, s)) {
                explain(one, word, voice);
                return;
            }
            const std::string_view marksText = rest;
            if (!readMarks(rest, t.steps, s) || !(rest.empty() || rest.front() == '+' || rest.front() == ',')) {
                problemAt(voice, word, "has " + inQuotes(marksText) + " after the note; write a length like :2, or ! ? v87 p50 m");
                return;
            }
            if (std::none_of(t.sounds.begin(), t.sounds.end(), [&](const Sound& o) { return o.pitch == s.pitch; })) t.sounds.push_back(s);
            if (rest.empty()) break;
            rest.remove_prefix(1);
        }
        // "C4+E4+G4!" means all of them.
        const Sound last = t.sounds.back();
        const bool shares = last.level && std::any_of(t.sounds.begin(), t.sounds.end(), [](const Sound& s) { return !s.level; });
        for (auto& s : t.sounds) apply(s, last);
        if (shares)
            for (auto& s : t.sounds)
                if (s.level->velocity == last.level->velocity) s.level = sharedLevel(*s.level);
        out.push_back(std::move(t));
    }

    // The longest front part that is a chord and is followed by marks: "iv7" is a chord, "Am7v90" has a velocity.
    void readSymbol(std::string_view word, const Voice& voice, Tokens& out) {
        for (std::size_t end = word.size(); end > 0; --end) {
            if (end < word.size() && std::string_view(":!?v").find(word[end]) == std::string_view::npos) continue;
            Token t;
            t.text = word;
            t.kind = Token::Kind::chord;
            Sound marks;
            std::string_view rest = word.substr(end);
            if (!readChordToken(word.substr(0, end), t) || !readMarks(rest, t.steps, marks) || !rest.empty()) continue;
            if (t.kind == Token::Kind::chord) t.sounds.push_back(marks);
            out.push_back(std::move(t));
            return;
        }
        problemAt(voice, word, "is not a chord; write a symbol such as Am7, F#m7b5 or C/E or a degree such as vi or V7, then its length like :2");
    }

    bool readChordToken(std::string_view symbol, Token& t) const {
        if (symbol == "N.C." || symbol == "NC") {
            t.kind = Token::Kind::rest;
            return true;
        }
        auto chord = readChord(symbol, place_.key);
        if (!chord) return false;
        t.chord = std::move(*chord);
        return true;
    }

    // A note name, the "x" of a drum line, or the name of a drum.
    static bool takeSound(std::string_view& rest, const Voice& voice, Sound& s) {
        if (rest.empty()) return false;
        if (voice.pitch >= 0 && std::string_view("xXg123456789oO").find(rest.front()) != std::string_view::npos && (rest.size() == 1 || std::string_view(":!?vpm+,").find(rest[1]) != std::string_view::npos)) {
            s = drumStep(rest.substr(0, 1), voice).sounds.front();
            rest.remove_prefix(1);
            return true;
        }
        std::size_t end = 1;
        while (end < rest.size() && (rest[end] == '#' || rest[end] == 'b' || static_cast<unsigned char>(rest[end]) >= 0x80)) ++end;
        if (end < rest.size() && rest[end] == '-') ++end;
        while (end < rest.size() && isDigit(rest[end])) ++end;
        if (const auto pitch = pitchNamed(rest.substr(0, end)); pitch && !(isDigit(rest.front()) && end < 2)) {
            s.pitch = *pitch;
            rest.remove_prefix(end);
            return true;
        }
        // The longest front part that names a drum and is followed by a mark or nothing.
        for (end = std::min(rest.find_first_of(":!?+,"), rest.size()); end >= 2; --end) {
            const auto* drum = findDrum(rest.substr(0, end));
            if (drum == nullptr || !(end == rest.size() || std::string_view(":!?vpm+,").find(rest[end]) != std::string_view::npos)) continue;
            s.pitch = drum->pitch;
            s.drum = true;
            rest.remove_prefix(end);
            return true;
        }
        return false;
    }

    void explain(std::string_view part, std::string_view word, const Voice& voice) {
        const std::string_view name = part.substr(0, part.find_first_of(":!?+,"));
        const auto digits = name.find_first_of("0123456789");
        const std::string_view letters = name.substr(0, digits);
        if (parsePitchClass(name)) {
            problemAt(voice, name, "needs an octave: write " + std::string(name) + "4 (C4 = middle C = 60)");
        } else if (voice.pitch < 0 && word.find_first_not_of(std::string(kDrumSigns) + "0") == std::string_view::npos && word.find_first_of("xX") != std::string_view::npos) {
            problemAt(voice, word, "looks like a drum pattern, but " + inQuotes(voice.name) + " is not a drum; name the line kick, snare, clap, hat, ohat, tom1, crash..., or after a pitch such as F#2/16:");
        } else if (parsePitchClass(letters) && digits != std::string_view::npos && name.find_first_not_of("0123456789", digits) == std::string_view::npos && name.size() - digits > 1) {
            problemAt(voice, name, "is out of range; notes go from C-1 to G9");
        } else if (digits != 0 && readChord(name, place_.key)) {
            problemAt(voice, name, "is a chord symbol: put symbols on a \"chords\" line, or write the notes, e.g. A3+C4+E4");
        } else if (voice.pitch >= 0) {
            problemAt(voice, word, "is not a drum step; write x X g 1-9 for a hit and - for nothing");
        } else {
            problemAt(voice, name.empty() ? word : name, "is not a note; write letter, # or b, and octave, e.g. F#4 (or - for a rest)");
        }
    }

    // ------------------------------------------------------------------------------------- placing
    Tick barStart(int bar) const { return place_.tempo.barStart(bar - 1); }
    Tick barLength(int bar) const { return barStart(bar + 1) - barStart(bar); }

    // A single rest or tie without a length fills its bar.
    static bool fillsBar(const Tokens& bar) noexcept { return bar.size() == 1 && bar[0].steps == 0 && (bar[0].kind == Token::Kind::rest || bar[0].kind == Token::Kind::hold); }

    static std::size_t countOf(const Tokens& tokens) noexcept {
        std::size_t n = tokens.size();
        for (const auto& t : tokens) n += countOf(t.inner);
        return n;
    }
    static std::int64_t stepsOf(const Tokens& bar) noexcept {
        std::int64_t sum = 0;
        for (const auto& t : bar) sum += t.steps > 0 ? t.steps : kMillion;
        return sum;
    }
    static Tick ticksOf(std::int64_t steps, Tick step) noexcept { return steps / kMillion * step + (steps % kMillion * step + kMillion / 2) / kMillion; }
    static std::string stepsText(std::int64_t steps) { return edit::beatsText(ticksOf(steps, kTicksPerBeat)); }

    // The grid of a line that names none: the one at which every bar is full.
    bool findGrid(const std::vector<Tokens>& bars, Voice& voice) {
        const int firstBar = voice.bar;
        std::vector<std::int64_t> counts;
        bool needed = false;
        for (const auto& g : kGrids) {
            bool fits = true;
            for (std::size_t i = 0; i < bars.size() && fits; ++i) {
                if (fillsBar(bars[i])) continue;
                needed = true;
                fits = ticksOf(stepsOf(bars[i]), g.step) == barLength(firstBar + static_cast<int>(i));
            }
            if (!fits) continue;
            voice.step = g.step;
            if (needed) remarks_.push_back((voice.name.empty() ? "line " + std::to_string(lineNumber_) : voice.name) + ": no grid given, read as /" + g.name);
            return true;
        }
        std::string list;
        for (const auto& bar : bars)
            if (const auto count = stepsOf(bar); !fillsBar(bar) && std::find(counts.begin(), counts.end(), count) == counts.end()) {
                counts.push_back(count);
                list += (list.empty() ? "" : ", ") + stepsText(count);
            }
        const std::string advice = "; add a grid to the header, e.g. " + (voice.name.empty() ? std::string("lead") : voice.name) + "/16:";
        voice.bar = 0;
        if (counts.size() > 1) problem(here(voice) + ": bars have different step counts [" + list + "]" + advice);
        else problem(here(voice) + ": no grid divides the bar into " + list + " steps" + advice);
        return false;
    }

    void placeBar(const Tokens& tokens, std::string_view text, Voice& voice) {
        if (entries_.size() > kMostNotes) return;
        const Tick start = barStart(voice.bar), length = barLength(voice.bar);
        std::vector<Tick> lengths;
        for (const auto& t : tokens) lengths.push_back(t.steps > 0 ? ticksOf(t.steps, voice.step.value_or(kTicksPerBeat)) : voice.step.value_or(0));
        if (fillsBar(tokens)) {
            lengths = {length};
        } else if (!voice.step) {                                   // a chord line without a grid
            const auto starts = shareBar(length, lengths);
            if (starts.empty()) {
                problem(here(voice) + ": the lengths do not fill a bar of " + edit::beatsText(length) + " beats: " + shortened(text, 100));
                return;
            }
            for (std::size_t i = 0; i < starts.size(); ++i) lengths[i] = (i + 1 < starts.size() ? starts[i + 1] : length) - starts[i];
        } else {
            Tick sum = 0;
            for (const Tick t : lengths) sum += t;
            if (sum != length) {
                const auto steps = [&](Tick ticks) { return edit::beatsText((ticks * kTicksPerBeat + *voice.step / 2) / *voice.step); };
                const auto grid = std::find_if(std::begin(kGrids), std::end(kGrids), [&](const Grid& g) { return g.step == *voice.step; });
                const Meter meter = place_.tempo.meterAt(start);
                problem(here(voice) + ": " + steps(sum) + (sum == *voice.step ? " step" : " steps") + ", a " + std::to_string(meter.num) + "/" + std::to_string(meter.den) + " bar at /" + grid->name + " has " + steps(length) +
                        (sum < length ? " (add " + steps(length - sum) : " (remove " + steps(sum - length)) + "): " + shortened(text, 100));
                return;
            }
        }
        placeTokens(tokens, lengths, start, voice);
    }

    void placeTokens(const Tokens& tokens, const std::vector<Tick>& lengths, Tick at, Voice& voice) {
        for (std::size_t i = 0; i < tokens.size(); at += lengths[i], ++i) {
            const auto& t = tokens[i];
            const Tick length = lengths[i];
            switch (t.kind) {
                case Token::Kind::rest:
                    voice.ringing.clear();
                    voice.begun = true;
                    break;
                case Token::Kind::hold:
                    if (voice.ringing.empty() && voice.begun) problemAt(voice, t.text, "holds a note, but a rest comes before it; write - for silence");
                    if (voice.chords)
                        for (const auto k : voice.ringing) voice.progression[k].length = at + length - voice.progression[k].start;
                    for (const auto k : voice.begun ? (voice.chords ? std::vector<std::size_t>() : voice.ringing) : voice.carried) {
                        entries_[k].note.length = at + length - (entries_[k].note.start + place_.origin);
                        entries_[k].slack.anyLength = false;
                    }
                    break;
                case Token::Kind::group: {
                    // Rounded together, so that the parts always fill the whole.
                    const std::int64_t total = stepsOf(t.inner);
                    std::vector<Tick> inner;
                    std::int64_t sum = 0;
                    Tick before = 0;
                    for (const auto& part : t.inner) {
                        sum += part.steps > 0 ? part.steps : kMillion;
                        const Tick end = std::llround(static_cast<double>(length) * static_cast<double>(sum) / static_cast<double>(total));
                        inner.push_back(end - before);
                        before = end;
                    }
                    placeTokens(t.inner, inner, at, voice);
                    break;
                }
                case Token::Kind::chord:
                    voice.ringing = {voice.progression.size()};
                    voice.begun = true;
                    voice.progression.push_back({t.chord, at, length});
                    voice.progressionMarks.push_back(t.sounds.front());
                    break;
                case Token::Kind::sounds:
                    voice.ringing.clear();
                    voice.begun = true;
                    for (const auto& s : t.sounds) {
                        voice.ringing.push_back(entries_.size());
                        addNote(s, at, length, t.steps > 0, voice);
                        if (voice.pitch >= 0 && std::find(voice.drums.begin(), voice.drums.end(), s.pitch) == voice.drums.end()) voice.drums.push_back(s.pitch);
                    }
                    break;
            }
        }
    }

    void addNote(const Sound& s, Tick songTick, Tick length, bool lengthGiven, Voice& voice) {
        const auto level = s.level.value_or(voice.level);
        const bool hit = s.drum && !lengthGiven;
        Entry e;
        e.drum = s.drum;
        e.note.pitch = static_cast<std::uint8_t>(s.pitch);
        e.note.velocity = static_cast<std::uint8_t>(level.velocity);
        e.note.chance = static_cast<std::uint8_t>(s.chance);
        e.note.muted = s.muted;
        e.note.start = songTick - place_.origin;
        e.note.length = std::max<Tick>(1, hit ? std::min(length, kDrumLength) : length);
        e.slack.lowestVelocity = static_cast<std::uint8_t>(std::max(1, level.low));
        e.slack.highestVelocity = static_cast<std::uint8_t>(std::min(127, level.high));
        e.slack.anyLength = hit;
        entries_.push_back(e);
        if (entries_.size() == kMostNotes + 1) problem(here(voice) + ": more than " + std::to_string(kMostNotes) + " notes");
        if (e.note.start >= 0 || voice.beforeClip) return;
        voice.beforeClip = true;
        problem(here(voice) + ": there are notes before the clip, which begins at bar " + std::to_string(place_.tempo.barIndexAt(std::max(place_.origin, place_.first)) + 1) + "; name the first bar with @, or leave it out");
    }

    // Turns the symbols of a line into notes.
    void voiceProgression(Voice& voice) {
        Progression progression;
        progression.chords = voice.progression;
        const auto voicings = voiceChords(progression);
        std::vector<std::string> named;
        std::string list;
        const bool rings = !voice.ringing.empty();
        voice.ringing.clear();
        for (std::size_t i = 0; i < voicings.size(); ++i) {
            std::string pitches;
            for (const int p : voicings[i]) {
                auto s = voice.progressionMarks[i];
                s.pitch = p;
                if (rings && i + 1 == voicings.size()) voice.ringing.push_back(entries_.size());
                addNote(s, progression.chords[i].start, progression.chords[i].length, true, voice);
                pitches += (pitches.empty() ? "" : "+") + spellPitch(p, place_.key);
            }
            const auto entry = progression.chords[i].chord.name + " = " + pitches;
            if (std::find(named.begin(), named.end(), entry) != named.end() || named.size() >= 12) continue;
            named.push_back(entry);
            list += (list.empty() ? "" : ", ") + entry;
        }
        if (!list.empty()) remarks_.push_back(voice.name + ": " + list);
    }

    void remember(const Voice& voice, int firstBar, int lastBar) {
        const Tick start = barStart(firstBar) - place_.origin, end = barStart(lastBar + 1) - place_.origin;
        spans_.push_back({start, end, voice.pitch});
        for (const int pitch : voice.drums) spans_.push_back({start, end, pitch});
        count(firstBar, lastBar);
        const auto& ringing = voice.begun ? voice.ringing : voice.carried;
        for (const auto k : ringing) entries_[k].slack.mayGoOn = true;
        if (voice.name.empty()) return;
        tails_[voice.name] = {lastBar + 1, ringing};
        if (voice.pitch >= 0) return;
        const auto known = std::find_if(ends_.begin(), ends_.end(), [&](const End& e) { return e.name == voice.name; });
        if (known == ends_.end()) ends_.push_back({voice.name, firstBar, lastBar});
        else *known = {voice.name, std::min(known->firstBar, firstBar), std::max(known->lastBar, lastBar)};
    }

    void count(int firstBar, int lastBar) {
        firstBar_ = voices_ == 0 ? firstBar : std::min(firstBar_, firstBar);
        lastBar_ = voices_ == 0 ? lastBar : std::max(lastBar_, lastBar);
        ++voices_;
    }

    // "@9:2.5 C4:0.5" or "+4.75 kick"
    void readPlaceLine(std::string_view line) {
        Voice voice;
        voice.step = kTicksPerBeat;
        const auto end = std::min(line.find_first_of(" \t"), line.size());
        const std::string_view where = line.substr(0, end);
        std::string_view rest = where.substr(1);
        Tick at = 0;
        bool good = false;
        if (where.front() == '+') {
            const auto beats = takeBeats(rest);
            good = beats && rest.empty();
            if (good) at = place_.origin + *beats;
        } else if (const auto bar = takeNumber(rest, kLastBar); bar && *bar > 0) {
            at = barStart(*bar);
            good = rest.empty();
            if (!good && rest.front() == ':') {
                rest.remove_prefix(1);
                const auto beat = takeDecimal(rest);
                const Meter meter = place_.tempo.meterAt(at);
                good = beat && rest.empty() && *beat >= kMillion && *beat < (meter.num + 1) * kMillion;
                if (good) at += ticksOf(*beat - kMillion, 4 * kTicksPerBeat / meter.den);
            }
        }
        if (!good) {
            problemAt(voice, where, "is not a place; write @bar:beat, e.g. @9:2.5 (the first beat is 1), or +beats from the start of the clip, e.g. +4.5");
            return;
        }

        std::string_view items = trimmed(line.substr(end));
        if (items.find('|') != std::string_view::npos) {
            problemAt(voice, items.substr(items.find('|'), 1), "does not belong here; a line that starts with a place has no bars");
            return;
        }
        const std::size_t problemsBefore = problemCount_;
        const auto tokens = readTokens(items, voice);
        if (problemCount_ > problemsBefore) return;
        std::vector<Tick> lengths;
        Tick last = at;
        for (const auto& t : tokens) lengths.push_back(t.steps > 0 ? ticksOf(t.steps, kTicksPerBeat) : kTicks16th);
        for (std::size_t i = 0; i + 1 < lengths.size(); ++i) last += lengths[i];
        const auto entriesBefore = static_cast<std::ptrdiff_t>(entries_.size());
        placeTokens(tokens, lengths, at, voice);
        const auto added = entries_.begin() + entriesBefore;
        if (problemCount_ == problemsBefore && added == entries_.end()) problemAt(voice, where, "is not followed by a note");
        if (problemCount_ > problemsBefore) return;
        const int firstBar = place_.tempo.barIndexAt(at) + 1, lastBar = place_.tempo.barIndexAt(last) + 1;
        const NoteText::Span span{barStart(firstBar) - place_.origin, barStart(lastBar + 1) - place_.origin, -1};
        // Drums called by name leave the other drums alone.
        if (std::all_of(added, entries_.end(), [](const Entry& e) { return e.drum; }))
            for (auto e = added; e != entries_.end(); ++e) spans_.push_back({span.start, span.end, e->note.pitch});
        else
            spans_.push_back(span);
        count(firstBar, lastBar);
    }

    // --------------------------------------------------------------------------------------- result
    NoteText finish() {
        std::stable_sort(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) { return noteOrder(a.note, b.note); });
        NoteText out;
        for (const auto& e : entries_) {
            out.notes.push_back(e.note);
            out.slack.push_back(e.slack);
        }
        // One span for bars that touch.
        std::sort(spans_.begin(), spans_.end(), [](const NoteText::Span& a, const NoteText::Span& b) { return a.pitch != b.pitch ? a.pitch < b.pitch : a.start < b.start; });
        for (const auto& s : spans_) {
            out.end = std::max(out.end, s.end);
            if (!out.spans.empty() && out.spans.back().pitch == s.pitch && s.start <= out.spans.back().end) out.spans.back().end = std::max(out.spans.back().end, s.end);
            else out.spans.push_back(s);
        }
        for (const auto& e : ends_)
            if (e.firstBar == ends_.front().firstBar && e.lastBar != ends_.front().lastBar) {
                remarks_.push_back(ends_.front().name + " ends with bar " + std::to_string(ends_.front().lastBar) + ", " + e.name + " with bar " + std::to_string(e.lastBar));
                break;
            }
        out.remarks = std::move(remarks_);
        return out;
    }

    struct Problem {
        int line;
        std::string text;
    };
    struct End {
        std::string name;
        int firstBar, lastBar;
    };
    struct Tail {
        int nextBar = 0;
        std::vector<std::size_t> ringing;
    };

    const NotePlace& place_;
    int lineNumber_;
    std::string_view line_;
    std::vector<Problem> problems_;             // up to two for each line
    std::size_t problemCount_ = 0;              // all of them
    std::vector<std::string> remarks_;
    std::vector<Entry> entries_;
    std::vector<NoteText::Span> spans_;
    std::vector<End> ends_;                     // of the pitched voices
    std::map<std::string, Tail> tails_;         // of every voice, by name
    std::optional<int> promisedBars_;
    int voices_ = 0, firstBar_ = 0, lastBar_ = 0;
};

}  // namespace

NotePlace notePlace(const Project& project, const Clip& clip, bool drums) {
    NotePlace place;
    place.tempo = TempoMap(project);
    place.origin = clip.start - clip.offset;
    place.first = clip.start;
    // A loop is described where it plays from its beginning for the first time.
    if (clip.loop && clip.loopLength > 0) place.origin = place.first = clip.start + floorMod(-clip.offset, clip.loopLength);
    place.key = project.key;
    place.drums = drums;
    return place;
}

Result<NoteText> parseNoteText(std::string_view text, const NotePlace& place, int firstLine) { return Reader(place, firstLine).read(text); }

std::vector<NoteTextPart> splitNoteText(std::string_view text) {
    std::vector<NoteTextPart> out;
    NoteTextPart part;
    std::size_t start = 0, at = 0;
    bool blank = true;                          // nothing but comments since `start`
    const auto close = [&](std::size_t end) {
        part.text = text.substr(start, end - start);
        if (!part.name.empty() || !blank) out.push_back(part);
        blank = true;
    };
    for (int line = 1; at < text.size(); ++line) {
        const auto end = std::min(text.find('\n', at), text.size());
        if (const auto name = trackHeader(text.substr(at, end - at))) {
            close(at);
            part.name = std::string(*name);
            part.firstLine = line + 1;
            start = std::min(end + 1, text.size());
        } else if (!saysNothing(text.substr(at, end - at))) {
            blank = false;
        }
        at = end + 1;
    }
    close(text.size());
    return out;
}

}  // namespace bitlody::music
