// Chords and bass lines.
#include "music/Generate.h"

#include "music/GenerateDetail.h"
#include "music/Rhythm.h"

#include <array>
#include <cstdlib>
#include <limits>
#include <string>
#include <utility>

namespace bitlody::music {

// ---------------------------------------------------------------------------------------- shared
namespace detail {

void tidy(std::vector<Note>& notes, Tick length) {
    std::erase_if(notes, [&](const Note& n) { return n.start < 0 || n.start >= length || n.length <= 0; });
    std::stable_sort(notes.begin(), notes.end(), noteOrder);
    std::array<Note*, 128> last{};
    for (auto& n : notes) {
        n.length = std::min(n.length, length - n.start);
        Note*& before = last[n.pitch];
        if (before != nullptr && before->start == n.start) {        // a double: the louder and longer one stays
            before->velocity = std::max(before->velocity, n.velocity);
            before->length = std::max(before->length, n.length);
            n.length = 0;
            continue;
        }
        if (before != nullptr) before->length = std::min(before->length, n.start - before->start);
        before = &n;
    }
    std::erase_if(notes, [](const Note& n) { return n.length <= 0; });
}

std::vector<Slice> slices(const Progression& progression) {
    const Tick bar = barTicks(progression.meter);
    std::vector<Slice> out;
    for (std::size_t i = 0; i < progression.chords.size(); ++i) {
        const auto& c = progression.chords[i];
        if (c.silent()) continue;
        for (Tick at = c.start; at < c.end();) {
            const Tick barStart = snapTickDown(at, bar), end = std::min(c.end(), barStart + bar);
            out.push_back({i, at, end, barStart});
            at = end;
        }
    }
    return out;
}

}  // namespace detail

using namespace detail;

namespace {

// A figure is a bar of sixteenths: X accent, x hit, "-" lets it ring, "." is silence. Longer bars start it again.
struct Hit {
    Tick start = 0, length = 0;
    double level = 1.0;
    char sound = 'x';
};

// The hits of a figure inside a slice. Where the slice starts there is always one, and it is a plain one: whatever the
// figure does there, a new chord wants its root.
std::vector<Hit> playFigure(std::string_view figureText, const Slice& slice) {
    std::vector<Hit> out;
    bool ringing = false;
    for (Tick t = slice.start, next = 0; t < slice.end; t = next) {
        const Tick inBar = t - slice.bar;
        next = std::min(slice.end, slice.bar + snapTickDown(inBar, kTicks16th) + kTicks16th);
        char c = figureText[static_cast<std::size_t>(inBar / kTicks16th) % figureText.size()];
        if (t == slice.start && c != 'X') c = 'x';
        if (c == '-') {
            if (ringing) out.back().length += next - t;
            continue;
        }
        ringing = c != '.';
        if (ringing) out.push_back({t, next - t, c == 'X' ? 1.0 : 0.88, c});
    }
    return out;
}

double accent(Tick at, const Progression& progression, double depth) {
    return 1.0 - depth * (1.0 - metricWeight(floorMod(at, barTicks(progression.meter)), progression.meter));
}

bool isCompound(const Meter& meter) noexcept { return meter.den >= 8 && meter.num % 3 == 0; }

}  // namespace

// ----------------------------------------------------------------------------------------- chords
const std::vector<StyleInfo>& chordStyles() {
    static const std::vector<StyleInfo> styles = {
        {"block", "Block chords", "柱式和弦", "Every chord is struck once per bar and held.", "每小节弹一次，按住整小节。"},
        {"pad", "Pad", "铺底", "Soft and seamless: notes shared by neighbouring chords are held through.", "轻柔连贯，前后和弦的共同音保持不断。"},
        {"strum", "Strummed", "扫弦", "Guitar strumming with down and up strokes.", "吉他式上下扫弦。"},
        {"broken", "Broken chords", "分解和弦", "One note at a time: low, high, middle, high.", "低、高、中、高依次弹出的分解和弦。"},
        {"arp_up", "Arpeggio up", "上行琶音", "The notes of the chord from low to high, over and over.", "从低到高循环的琶音。"},
        {"arp_down", "Arpeggio down", "下行琶音", "The notes of the chord from high to low.", "从高到低循环的琶音。"},
        {"arp_updown", "Arpeggio up and down", "上下琶音", "Up and back down without repeating the ends.", "先上行再下行，两端不重复。"},
        {"arp_random", "Random arpeggio", "随机琶音", "The notes of the chord in random order, never twice in a row.", "随机顺序的琶音，不连续重复。"},
        {"stabs", "Stabs", "短促和弦", "Short syncopated hits, as in house and disco.", "短促的切分和弦，常见于浩室与迪斯科。"},
        {"offbeat", "Offbeat", "反拍和弦", "Short chords between the beats, as in house, ska and reggae.", "落在反拍上的短和弦，常见于浩室、斯卡与雷鬼。"},
        {"eighths", "Driving eighths", "八分推进", "Steady repeated eighths with accents on the beat, the sound of the 80s.", "持续的八分音符，重音在拍上，八十年代风格。"},
        {"comp", "Laid-back comping", "慵懒伴奏", "A long and a short chord per bar, as in jazz, soul and lo-fi.", "每小节一长一短，适合爵士、灵魂乐与 lo-fi。"},
    };
    return styles;
}

std::optional<ChordStyle> findChordStyle(std::string_view id) noexcept {
    const auto i = indexOf(chordStyles(), id);
    return i ? std::optional<ChordStyle>(static_cast<ChordStyle>(*i)) : std::nullopt;
}

namespace {

bool isArpeggio(ChordStyle s) noexcept { return s == ChordStyle::arpUp || s == ChordStyle::arpDown || s == ChordStyle::arpUpDown || s == ChordStyle::arpRandom; }

// The hits of the styles that strike whole chords.
std::vector<Hit> chordHits(const Progression& progression, const Slice& slice, const ChordOptions& options) {
    const Meter& meter = progression.meter;
    const Tick eighth = kTicksPerBeat / 2;
    std::vector<Hit> out;
    switch (options.style) {
        case ChordStyle::strum: {
            // Down on the pulses, up just before them. Four beats leave out the third down stroke: D - D U - U D U.
            const auto pulses = barPulses(meter);
            for (std::size_t p = 0; p < pulses.size(); ++p) {
                const Tick next = p + 1 < pulses.size() ? pulses[p + 1] : barTicks(meter);
                if (!(pulses.size() == 4 && p == 2)) out.push_back({slice.bar + pulses[p], 0, p % 2 == 1 ? 1.0 : 0.92, 'D'});
                if (p > 0 || isCompound(meter)) out.push_back({slice.bar + next - eighth, 0, 0.72, 'U'});
            }
            std::erase_if(out, [&](const Hit& h) { return h.start < slice.start || h.start >= slice.end; });
            if (out.empty() || out.front().start > slice.start) out.insert(out.begin(), {slice.start, 0, 0.95, 'D'});
            for (std::size_t i = 0; i < out.size(); ++i)
                out[i].length = gated((i + 1 < out.size() ? out[i + 1].start : slice.end) - out[i].start, options.gate, 1.0);
            break;
        }
        case ChordStyle::stabs: {
            static constexpr std::string_view simple[] = {"X--x--x-X--x--x-", "X--x--x---x--x--", "X-----x--x------", "--X--X----X--X--"};
            static constexpr std::string_view compound[] = {"X---x-X---x-", "X-----X-x---"};
            out = playFigure(isCompound(meter) ? compound[figure(options.seed, std::size(compound))] : simple[figure(options.seed, std::size(simple))], slice);
            for (auto& h : out) h.length = std::min(h.length, gated(eighth, options.gate, 0.5));
            break;
        }
        case ChordStyle::comp: {
            static constexpr std::string_view simple[] = {"X-----x---......", "X---..x-----....", "X---------x---..", "X---..x-..x---.."};
            static constexpr std::string_view compound[] = {"X-----....x-", "X---..x-----"};
            out = playFigure(isCompound(meter) ? compound[figure(options.seed, std::size(compound))] : simple[figure(options.seed, std::size(simple))], slice);
            for (auto& h : out) h.length = gated(h.length, options.gate, 1.0);
            break;
        }
        case ChordStyle::offbeat: {
            const auto pulses = barPulses(meter);
            for (Tick t = slice.bar + eighth; t < slice.end; t += eighth) {
                const bool pulse = std::find(pulses.begin(), pulses.end(), t - slice.bar) != pulses.end();
                if (t >= slice.start && !pulse) out.push_back({t, std::min(slice.end - t, gated(eighth, options.gate, 0.5)), 1.0, 'x'});
            }
            break;
        }
        case ChordStyle::eighths: {
            const Tick step = stepTicks(options.rate, 0.5);
            for (Tick t = slice.start; t < slice.end; t += step)
                out.push_back({t, std::min(slice.end - t, gated(step, options.gate, 0.6)), accent(t, progression, 0.6), 'x'});
            break;
        }
        default: out.push_back({slice.start, gated(slice.end - slice.start, options.gate, 1.0), 1.0, 'x'}); break;
    }
    return out;
}

void playArpeggio(const Progression& progression, const Slice& slice, const std::vector<int>& voicing, const ChordOptions& options, Dice& dice, std::vector<Note>& out) {
    std::vector<int> order;
    if (options.style == ChordStyle::broken) {
        // Low, high, middle, high: C G E G, and C G E B for four voices.
        const auto n = static_cast<int>(voicing.size());
        for (int i = 0; i < n - 1; ++i) {
            order.push_back(voicing[static_cast<std::size_t>(i)]);
            order.push_back(voicing[static_cast<std::size_t>(std::min(i + 2, n - 1))]);
        }
        if (n > 3) order.resize(static_cast<std::size_t>(2 * n - 4));
        if (n == 1) order = voicing;
    } else {
        for (int o = 0; o < std::clamp(options.octaves, 1, 4); ++o)
            for (const int p : voicing)
                if (p + 12 * o <= 127) order.push_back(p + 12 * o);
        std::sort(order.begin(), order.end());
        order.erase(std::unique(order.begin(), order.end()), order.end());
        if (options.style == ChordStyle::arpDown) std::reverse(order.begin(), order.end());
        if (options.style == ChordStyle::arpUpDown)
            for (std::size_t i = order.size(); i-- > 2;) order.push_back(order[i - 1]);
    }

    const Tick step = stepTicks(options.rate, options.style == ChordStyle::broken ? 0.5 : 0.25);
    const double usualGate = options.style == ChordStyle::broken ? 1.0 : 0.8;
    std::size_t index = 0;
    for (Tick t = slice.start; t < slice.end; t += step) {
        const Tick length = std::min(slice.end - t, gated(step, options.gate, usualGate));
        out.push_back(makeNote(order[index], options.velocity * accent(t, progression, 0.5), t, length));
        if (options.style == ChordStyle::arpRandom && order.size() > 1)
            index = (index + 1 + static_cast<std::size_t>(dice.below(static_cast<int>(order.size()) - 1))) % order.size();
        else
            index = (index + 1) % order.size();
    }
}

}  // namespace

std::vector<Note> chordNotes(const Progression& progression, const ChordOptions& options) {
    VoicingOptions voicing = options.voicing;
    if (options.style == ChordStyle::strum && voicing.voices == 0) voicing.voices = 5;
    const auto voicings = voiceChords(progression, voicing);

    std::vector<Note> notes;
    Dice dice(options.seed);
    for (const auto& slice : slices(progression)) {
        const auto& voices = voicings[slice.chord];
        if (isArpeggio(options.style) || options.style == ChordStyle::broken) {
            playArpeggio(progression, slice, voices, options, dice, notes);
        } else if (options.style == ChordStyle::pad) {
            for (const int p : voices) {
                const auto held = std::find_if(notes.rbegin(), notes.rend(), [&](const Note& n) { return n.pitch == p; });
                if (held != notes.rend() && held->end() == slice.start) held->length += slice.end - slice.start;
                else notes.push_back(makeNote(p, options.velocity * (p == voices.back() ? 0.85 : 0.78), slice.start, slice.end - slice.start));
            }
        } else {
            for (const auto& hit : chordHits(progression, slice, options)) {
                const auto n = static_cast<int>(voices.size());
                const bool up = hit.sound == 'U', strummed = up || hit.sound == 'D';
                const Tick spread = !strummed ? 0 : std::min<Tick>(up ? 10 : 14, hit.length / (2 * n));
                for (int i = up && n > 3 ? n - 3 : 0; i < n; ++i) {
                    // The melody of the top voice stands out, inner voices step back.
                    const double level = i + 1 == n ? 1.0 : i == 0 ? 0.95 : 0.9;
                    const Tick delay = spread * (up ? n - 1 - i : i);
                    notes.push_back(makeNote(voices[static_cast<std::size_t>(i)], options.velocity * hit.level * level, hit.start + delay, hit.length - delay));
                }
            }
        }
        if (options.leftHand) notes.push_back(makeNote(bassPitch(progression.chords[slice.chord].chord, 36), options.velocity * 0.92, slice.start, slice.end - slice.start));
    }
    tidy(notes, progression.length());
    return notes;
}

// ------------------------------------------------------------------------------------------- bass
const std::vector<StyleInfo>& bassStyles() {
    static const std::vector<StyleInfo> styles = {
        {"roots", "Long roots", "长根音", "The root of every chord, held.", "每个和弦的根音，长音。"},
        {"eighths", "Driving eighths", "八分推进", "Repeated eighths on the root, for rock and synthwave.", "根音八分连奏，适合摇滚与合成器浪潮。"},
        {"octaves", "Octaves", "八度跳跃", "Eighths that jump between the root and its octave, for disco.", "根音与高八度交替，适合迪斯科。"},
        {"offbeat", "Offbeat", "反拍", "Between the kicks, so the kick drum has room without ducking.", "落在底鼓之间，不需要侧链也能让出空间。"},
        {"rolling", "Rolling", "滚动贝斯", "Three sixteenths after every kick, for trance and techno.", "每个底鼓之后三个十六分音符，适合出神与科技舞曲。"},
        {"syncopated", "Syncopated", "切分", "A groove of root, fifth and octave, for funk, pop and hip hop.", "根音、五度与八度组成的切分律动，适合放克、流行与嘻哈。"},
        {"walking", "Walking", "行走贝斯", "One note per beat that leads into the next chord, for jazz.", "每拍一个音，走向下一个和弦，适合爵士。"},
        {"arpeggio", "Chip arpeggio", "芯片琶音", "Fast root, octave and fifth, for chiptune.", "根音、八度、五度的快速琶音，适合芯片音乐。"},
    };
    return styles;
}

std::optional<BassStyle> findBassStyle(std::string_view id) noexcept {
    const auto i = indexOf(bassStyles(), id);
    return i ? std::optional<BassStyle>(static_cast<BassStyle>(*i)) : std::nullopt;
}

namespace {

// Chord notes above the bass note of a chord.
struct BassTones {
    int root = 0, fifth = 0, octave = 0;
};

BassTones bassTones(const Chord& chord, int low) {
    BassTones t;
    t.root = bassPitch(chord, low);
    t.octave = t.root + 12;
    // The chord note closest to a fifth above the bass; for C/E that is C, not B.
    int best = 100;
    for (const int i : chord.intervals) {
        const int up = static_cast<int>(floorMod(chord.root + i - t.root, 12));
        if (up == 0 || std::abs(up - 7) >= best) continue;
        best = std::abs(up - 7);
        t.fifth = t.root + up;
    }
    if (best == 100) t.fifth = t.octave;
    return t;
}

// A line of one note per pulse: the root where a chord begins, chord and scale notes in between, and a last note that
// leads to the next root. The cheapest path through all pitches wins; the seed adds a little taste.
void playWalking(const Progression& progression, const BassOptions& options, std::vector<Note>& out) {
    struct Beat { Tick start = 0, length = 0; std::size_t chord = 0; bool first = false, last = false, strong = false; };
    std::vector<Beat> beats;
    const auto pulses = barPulses(progression.meter);
    for (const auto& s : slices(progression)) {
        const bool chordStarts = s.start == progression.chords[s.chord].start;
        beats.push_back({s.start, 0, s.chord, chordStarts, false, true});
        for (const Tick p : pulses)
            if (s.bar + p > s.start && s.bar + p < s.end) beats.push_back({s.bar + p, 0, s.chord, false, false, metricWeight(p, progression.meter) >= 0.9});
        for (std::size_t i = beats.size(); i-- > 0 && beats[i].start >= s.start;) beats[i].length = (i + 1 < beats.size() ? beats[i + 1].start : s.end) - beats[i].start;
        if (s.end == progression.chords[s.chord].end()) beats.back().last = true;
    }
    if (beats.empty()) return;

    constexpr int kSpan = 20;           // E1 to B2 by default
    constexpr double kNever = 1.0e6;
    const int low = std::clamp(options.low, 0, 127 - kSpan);
    const std::size_t n = beats.size();
    using Row = std::array<double, kSpan>;
    const auto isChordTone = [&](const Beat& b, int pitch) {
        const auto& c = progression.chords[b.chord].chord;
        const int interval = static_cast<int>(floorMod(pitch - c.root, 12));
        return std::any_of(c.intervals.begin(), c.intervals.end(), [&](int i) { return i % 12 == interval; });
    };
    Dice dice(options.seed);
    std::vector<Row> node(n);
    for (std::size_t b = 0; b < n; ++b) {
        const auto& chord = progression.chords[beats[b].chord].chord;
        for (int i = 0; i < kSpan; ++i) {
            const int p = low + i;
            const bool root = floorMod(p - (chord.bass >= 0 ? chord.bass : chord.root), 12) == 0;
            double cost = 0.04 * std::abs(i - 9) + 0.6 * dice.unit();
            if (beats[b].first) cost += root ? 0.0 : kNever;
            else if (isChordTone(beats[b], p)) cost += beats[b].strong ? 0.0 : 0.15;
            else if (inScale(p, options.key.root, options.key.scale)) cost += beats[b].strong ? 0.8 : 0.2;
            else cost += beats[b].last ? 0.5 : kNever;              // a semitone below or above the next root, see below
            node[b][static_cast<std::size_t>(i)] = cost;
        }
    }
    const auto move = [&](const Beat& from, int a, int b) {
        const int distance = std::abs(a - b);
        if (from.last && !(isChordTone(from, low + a) || inScale(low + a, options.key.root, options.key.scale)) && distance != 1) return kNever;
        if (distance == 0) return 2.5;
        if (from.last) return distance == 1 ? 0.0 : distance == 2 ? 0.1 : distance == 5 || distance == 7 ? 0.5 : 1.5;
        return distance <= 2 ? 0.0 : distance <= 4 ? 0.25 : distance == 5 || distance == 7 ? 0.6 : distance == 12 ? 1.0 : 1.8;
    };

    // The way back to the first note counts too, so every possible first note is tried.
    double best = std::numeric_limits<double>::max();
    std::vector<int> path;
    for (int begin = 0; begin < kSpan; ++begin) {
        if (node[0][static_cast<std::size_t>(begin)] >= kNever) continue;
        Row cost;
        cost.fill(4.0 * kNever);
        cost[static_cast<std::size_t>(begin)] = node[0][static_cast<std::size_t>(begin)];
        std::vector<std::array<int, kSpan>> previous(n);
        for (std::size_t b = 1; b < n; ++b) {
            Row next;
            next.fill(std::numeric_limits<double>::max());
            for (int from = 0; from < kSpan; ++from)
                for (int to = 0; to < kSpan; ++to) {
                    const double c = cost[static_cast<std::size_t>(from)] + move(beats[b - 1], from, to) + node[b][static_cast<std::size_t>(to)];
                    if (c >= next[static_cast<std::size_t>(to)]) continue;
                    next[static_cast<std::size_t>(to)] = c;
                    previous[b][static_cast<std::size_t>(to)] = from;
                }
            cost = next;
        }
        for (int last = 0; last < kSpan; ++last) {
            const double total = cost[static_cast<std::size_t>(last)] + (n > 1 ? move(beats.back(), last, begin) : 0.0);
            if (total >= best) continue;
            best = total;
            path.assign(n, last);
            for (std::size_t b = n - 1; b > 0; --b) path[b - 1] = previous[b][static_cast<std::size_t>(path[b])];
        }
    }
    for (std::size_t b = 0; b < n; ++b)
        out.push_back(makeNote(low + path[b], options.velocity * accent(beats[b].start, progression, 0.6), beats[b].start, gated(beats[b].length, options.gate, 1.0)));
}

}  // namespace

std::vector<Note> bassNotes(const Progression& progression, const BassOptions& options) {
    std::vector<Note> notes;
    const Tick eighth = kTicksPerBeat / 2;
    const auto add = [&](int pitch, Tick start, Tick length, double level) { notes.push_back(makeNote(pitch, options.velocity * level, start, length)); };
    if (options.style == BassStyle::walking) playWalking(progression, options, notes);
    const auto pulses = barPulses(progression.meter);
    const auto isPulse = [&](Tick inBar) { return std::find(pulses.begin(), pulses.end(), inBar) != pulses.end(); };

    for (const auto& s : slices(progression)) {
        const auto tones = bassTones(progression.chords[s.chord].chord, options.low);
        // Steps of one length that go round a list of pitches.
        const auto steps = [&](double usualRate, double usualGate, double depth, const std::vector<int>& pitches) {
            const Tick step = stepTicks(options.rate, usualRate);
            std::size_t i = 0;
            for (Tick t = s.start; t < s.end; t += step) add(pitches[i++ % pitches.size()], t, std::min(s.end - t, gated(step, options.gate, usualGate)), accent(t, progression, depth));
        };
        switch (options.style) {
            case BassStyle::roots: add(tones.root, s.start, gated(s.end - s.start, options.gate, 1.0), 1.0); break;
            case BassStyle::eighths: steps(0.5, 0.8, 0.5, {tones.root}); break;
            case BassStyle::octaves:
                if (isCompound(progression.meter)) steps(0.5, 0.75, 0.3, {tones.root, tones.octave, tones.octave});
                else steps(0.5, 0.75, 0.3, {tones.root, tones.octave});
                break;
            case BassStyle::arpeggio: steps(0.25, 0.8, 0.5, {tones.root, tones.octave, tones.fifth, tones.octave}); break;
            case BassStyle::offbeat:
                for (Tick t = s.bar + eighth; t < s.end; t += eighth)
                    if (t >= s.start && !isPulse(t - s.bar)) add(tones.root, t, std::min(s.end - t, gated(eighth, options.gate, 0.9)), 1.0);
                break;
            case BassStyle::rolling:
                for (Tick t = s.bar + kTicks16th; t < s.end; t += kTicks16th)
                    if (t >= s.start && !isPulse(t - s.bar)) add(tones.root, t, std::min(s.end - t, gated(kTicks16th, options.gate, 0.8)), (t - s.bar) % eighth == 0 ? 1.0 : 0.85);
                break;
            case BassStyle::syncopated: {
                static constexpr std::string_view figures[] = {"X--x--x---x-x-f-", "X..x.xo.x..xf.o.", "X-----xx--o---f-", "X-x.o-x..xf-x.o-"};
                static constexpr std::string_view compound[] = {"X---x-x-f-o-", "X-----x-x-f-"};
                const auto text = isCompound(progression.meter) ? compound[figure(options.seed, std::size(compound))] : figures[figure(options.seed, std::size(figures))];
                for (const auto& hit : playFigure(text, s))
                    add(hit.sound == 'o' ? tones.octave : hit.sound == 'f' ? tones.fifth : tones.root, hit.start, gated(hit.length, options.gate, 0.9), hit.level);
                break;
            }
            case BassStyle::walking: break;
        }
    }
    tidy(notes, progression.length());
    return notes;
}

}  // namespace bitlody::music
