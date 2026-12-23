// Standard MIDI Files, see MidiFile.h. In this order: names, reading, adding to a song, taking from a song, writing.
#include "core/MidiFile.h"

#include "core/Edit.h"
#include "core/Music.h"
#include "core/TempoMap.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <initializer_list>
#include <iterator>
#include <map>
#include <unordered_set>
#include <utility>

namespace bitlody {

namespace {

using edit::isParameterMessage;
using edit::isPedal;
using edit::neutralValue;

constexpr int kVolume = 7, kPan = 10;
constexpr int kDrumChannel = 9;                 // counted from 0
constexpr int kProgram = 1000;                  // while a file is read, program changes are kept among the controllers

// General MIDI wants 40 log10(volume); the default of 100 is a fader at 0 dB. Pan 0 and 1 are both hard left.
double volumeToDb(int value) { return value <= 0 ? kSilenceDb : roundTo(40.0 * std::log10(value / 100.0), 2); }
int dbToVolume(double db) { return db <= kSilenceDb ? 0 : static_cast<int>(std::lround(std::clamp(100.0 * std::pow(10.0, db / 40.0), 1.0, 127.0))); }
double toPan(int value) { return roundTo(std::clamp((value - 64) / 63.0, -1.0, 1.0), 3); }
int fromPan(double pan) { return 64 + static_cast<int>(std::lround(63.0 * std::clamp(pan, -1.0, 1.0))); }

struct SoundName { const char *en, *zh; };
constexpr std::array<SoundName, 128> kSounds = {{
    {"Acoustic Grand Piano", "大钢琴"}, {"Bright Acoustic Piano", "明亮钢琴"}, {"Electric Grand Piano", "电大钢琴"}, {"Honky-tonk Piano", "酒吧钢琴"},
    {"Electric Piano 1", "电钢琴 1"}, {"Electric Piano 2", "电钢琴 2"}, {"Harpsichord", "羽管键琴"}, {"Clavinet", "击弦键琴"},
    {"Celesta", "钢片琴"}, {"Glockenspiel", "钟琴"}, {"Music Box", "八音盒"}, {"Vibraphone", "颤音琴"},
    {"Marimba", "马林巴"}, {"Xylophone", "木琴"}, {"Tubular Bells", "管钟"}, {"Dulcimer", "扬琴"},
    {"Drawbar Organ", "拉杆风琴"}, {"Percussive Organ", "打击风琴"}, {"Rock Organ", "摇滚风琴"}, {"Church Organ", "教堂管风琴"},
    {"Reed Organ", "簧风琴"}, {"Accordion", "手风琴"}, {"Harmonica", "口琴"}, {"Tango Accordion", "探戈手风琴"},
    {"Nylon Guitar", "尼龙弦吉他"}, {"Steel Guitar", "钢弦吉他"}, {"Jazz Guitar", "爵士电吉他"}, {"Clean Guitar", "清音电吉他"},
    {"Muted Guitar", "闷音电吉他"}, {"Overdriven Guitar", "过载电吉他"}, {"Distortion Guitar", "失真电吉他"}, {"Guitar Harmonics", "吉他泛音"},
    {"Acoustic Bass", "原声贝斯"}, {"Finger Bass", "指弹贝斯"}, {"Pick Bass", "拨片贝斯"}, {"Fretless Bass", "无品贝斯"},
    {"Slap Bass 1", "击弦贝斯 1"}, {"Slap Bass 2", "击弦贝斯 2"}, {"Synth Bass 1", "合成贝斯 1"}, {"Synth Bass 2", "合成贝斯 2"},
    {"Violin", "小提琴"}, {"Viola", "中提琴"}, {"Cello", "大提琴"}, {"Contrabass", "低音提琴"},
    {"Tremolo Strings", "震音弦乐"}, {"Pizzicato Strings", "拨奏弦乐"}, {"Orchestral Harp", "竖琴"}, {"Timpani", "定音鼓"},
    {"String Ensemble 1", "弦乐合奏 1"}, {"String Ensemble 2", "弦乐合奏 2"}, {"Synth Strings 1", "合成弦乐 1"}, {"Synth Strings 2", "合成弦乐 2"},
    {"Choir Aahs", "合唱“啊”"}, {"Voice Oohs", "人声“呜”"}, {"Synth Voice", "合成人声"}, {"Orchestra Hit", "乐队齐奏"},
    {"Trumpet", "小号"}, {"Trombone", "长号"}, {"Tuba", "大号"}, {"Muted Trumpet", "弱音小号"},
    {"French Horn", "圆号"}, {"Brass Section", "铜管组"}, {"Synth Brass 1", "合成铜管 1"}, {"Synth Brass 2", "合成铜管 2"},
    {"Soprano Sax", "高音萨克斯"}, {"Alto Sax", "中音萨克斯"}, {"Tenor Sax", "次中音萨克斯"}, {"Baritone Sax", "上低音萨克斯"},
    {"Oboe", "双簧管"}, {"English Horn", "英国管"}, {"Bassoon", "大管"}, {"Clarinet", "单簧管"},
    {"Piccolo", "短笛"}, {"Flute", "长笛"}, {"Recorder", "竖笛"}, {"Pan Flute", "排箫"},
    {"Blown Bottle", "吹瓶声"}, {"Shakuhachi", "尺八"}, {"Whistle", "口哨"}, {"Ocarina", "陶笛"},
    {"Square Lead", "方波主音"}, {"Sawtooth Lead", "锯齿波主音"}, {"Calliope Lead", "汽笛风琴主音"}, {"Chiff Lead", "吹管主音"},
    {"Charang Lead", "恰朗戈主音"}, {"Voice Lead", "人声主音"}, {"Fifths Lead", "五度主音"}, {"Bass and Lead", "贝斯加主音"},
    {"New Age Pad", "新世纪铺底"}, {"Warm Pad", "温暖铺底"}, {"Polysynth Pad", "复音合成铺底"}, {"Choir Pad", "合唱铺底"},
    {"Bowed Pad", "弓弦铺底"}, {"Metallic Pad", "金属铺底"}, {"Halo Pad", "光环铺底"}, {"Sweep Pad", "扫频铺底"},
    {"Rain", "雨滴"}, {"Soundtrack", "电影配乐"}, {"Crystal", "水晶"}, {"Atmosphere", "大气"},
    {"Brightness", "明亮"}, {"Goblins", "精灵"}, {"Echoes", "回声"}, {"Sci-fi", "科幻"},
    {"Sitar", "西塔琴"}, {"Banjo", "班卓琴"}, {"Shamisen", "三味线"}, {"Koto", "日本筝"},
    {"Kalimba", "卡林巴琴"}, {"Bagpipe", "风笛"}, {"Fiddle", "民间提琴"}, {"Shanai", "唢呐"},
    {"Tinkle Bell", "叮当铃"}, {"Agogo", "阿哥哥铃"}, {"Steel Drums", "钢鼓"}, {"Woodblock", "木鱼"},
    {"Taiko Drum", "太鼓"}, {"Melodic Tom", "旋律嗵鼓"}, {"Synth Drum", "合成鼓"}, {"Reverse Cymbal", "反向镲"},
    {"Guitar Fret Noise", "吉他品丝噪声"}, {"Breath Noise", "呼吸声"}, {"Seashore", "海浪"}, {"Bird Tweet", "鸟鸣"},
    {"Telephone Ring", "电话铃"}, {"Helicopter", "直升机"}, {"Applause", "掌声"}, {"Gunshot", "枪声"},
}};

// ------------------------------------------------------------------------------------------- texts
bool isUtf8(std::string_view s) {
    for (std::size_t i = 0; i < s.size();) {
        const auto byte = [&](std::size_t k) { return i + k < s.size() ? static_cast<unsigned>(static_cast<unsigned char>(s[i + k])) : 0u; };
        const unsigned first = byte(0), second = byte(1);
        const std::size_t size = first < 0x80 ? 1 : first >= 0xC2 && first <= 0xDF ? 2 : first >= 0xE0 && first <= 0xEF ? 3 : first >= 0xF0 && first <= 0xF4 ? 4 : 0;
        if (size == 0) return false;
        for (std::size_t k = 1; k < size; ++k)
            if ((byte(k) & 0xC0u) != 0x80u) return false;
        // Too long for its value, half of a surrogate pair, beyond the last character.
        if ((first == 0xE0 && second < 0xA0) || (first == 0xED && second > 0x9F) || (first == 0xF0 && second < 0x90) || (first == 0xF4 && second > 0x8F)) return false;
        i += size;
    }
    return true;
}

// The encoding of names in MIDI files is not specified: new files have UTF-8, old ones mostly the Western code
// page of Windows. The result is always valid UTF-8 without control characters.
std::string textOf(std::string_view bytes) {
    static constexpr std::array<int, 32> from128 = {0x20AC, '?', 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, '?', 0x017D, '?',
                                                    '?', 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, '?', 0x017E, 0x0178};
    const bool utf8 = isUtf8(bytes);
    std::string out;
    for (const char ch : bytes) {
        const int byte = static_cast<unsigned char>(ch);
        const int code = byte < 32 || byte == 127 ? ' ' : !utf8 && byte >= 128 && byte < 160 ? from128[static_cast<std::size_t>(byte - 128)] : byte;
        if (utf8 || code < 0x80) {
            out += static_cast<char>(code);
        } else if (code < 0x800) {
            out += static_cast<char>(0xC0 | (code >> 6));
            out += static_cast<char>(0x80 | (code & 63));
        } else {
            out += static_cast<char>(0xE0 | (code >> 12));
            out += static_cast<char>(0x80 | ((code >> 6) & 63));
            out += static_cast<char>(0x80 | (code & 63));
        }
    }
    const auto first = out.find_first_not_of(' ');
    return first == std::string::npos ? std::string() : out.substr(first, out.find_last_not_of(' ') - first + 1);
}

// ----------------------------------------------------------------------------------------- reading
// Goes through the bytes once. After the end there are only zeros, and `ok` is false.
struct Cursor {
    std::string_view data;
    std::size_t at = 0;
    bool ok = true;

    std::size_t left() const noexcept { return data.size() - at; }
    int byte() noexcept {
        if (left() == 0) {
            ok = false;
            return 0;
        }
        return static_cast<unsigned char>(data[at++]);
    }
    std::uint32_t number(int bytes) noexcept {
        std::uint32_t v = 0;
        for (int i = 0; i < bytes; ++i) v = (v << 8) | static_cast<std::uint32_t>(byte());
        return v;
    }
    // Seven bits in each of at most four bytes.
    std::uint32_t variable() noexcept {
        std::uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            const int b = byte();
            v = (v << 7) | static_cast<std::uint32_t>(b & 127);
            if (b < 128) return v;
        }
        ok = false;
        return v;
    }
    std::string_view take(std::size_t size) {
        if (size > left()) ok = false;
        const auto part = data.substr(at, size);
        at += part.size();
        return part;
    }
};

// What one track of a file sends on one channel.
struct Strand {
    std::vector<Note> notes;                            // length 0: it still sounds
    std::vector<ControlPoint> controls;                 // and program changes
    std::map<int, std::deque<std::size_t>> sounding;    // by pitch: the notes without an end, the oldest first
    std::map<int, int> values;                          // the last value of each controller

    void control(int kind, int value, Tick at) {
        controls.push_back({at, kind, value});
        values[kind] = value;
    }
    void start(int pitch, int velocity, Tick at) {
        Note n;
        n.pitch = static_cast<std::uint8_t>(pitch);
        n.velocity = static_cast<std::uint8_t>(velocity);
        n.start = at;
        n.length = 0;
        sounding[pitch].push_back(notes.size());
        notes.push_back(n);
    }
    void end(std::deque<std::size_t>& started, Tick at) {
        Note& n = notes[started.front()];
        n.length = at > n.start ? at - n.start : edit::kShortest;
        started.pop_front();
    }
    void end(int pitch, Tick at) {
        if (const auto it = sounding.find(pitch); it != sounding.end() && !it->second.empty()) end(it->second, at);
    }
    int endAll(Tick at) {
        int count = 0;
        for (auto& [pitch, started] : sounding)
            for (; !started.empty(); ++count) end(started, at);
        return count;
    }
    // "Reset all controllers" leaves alone what belongs to the sound rather than to the playing.
    void reset(Tick at) {
        for (auto& [kind, value] : values) {
            const bool isPlaying = kind == 1 || kind == 11 || isPedal(kind) || kind == ControlPoint::pitchBend || kind == ControlPoint::pressure;
            if (!isPlaying || value == neutralValue(kind)) continue;
            value = neutralValue(kind);
            controls.push_back({at, kind, value});
        }
    }
};

struct SourceTrack {
    std::string name, instrument;
    int port = 0;
    std::map<int, Strand> strands;                      // by channel, 16 for each port
};

// Registered parameter 0 is the range of the pitch bend: controllers 101 and 100 choose the parameter, 6 sets it.
int bendRangeOf(const std::vector<ControlPoint>& controls) {
    int high = 127, low = 127, range = 2;
    for (const auto& c : controls) {
        if (c.kind == 101) high = c.value;
        else if (c.kind == 100) low = c.value;
        else if (c.kind == 99 || c.kind == 98) high = low = 127;                // another kind of parameter
        else if (c.kind == 6 && high == 0 && low == 0) range = c.value;
    }
    return range;
}

class Reader {
public:
    Result<MidiFile> run(std::string_view bytes) {
        const auto begin = bytes.substr(0, 1024).find("MThd");                  // some files have a wrapper around them (RMID)
        if (begin == std::string_view::npos) return makeError("bad_file", "This is not a MIDI file: it does not begin with \"MThd\".");
        Cursor in{bytes.substr(begin + 4)};
        const std::size_t headerSize = in.number(4);
        Cursor header{in.take(headerSize)};
        const auto format = header.number(2);
        header.number(2);                               // the number of tracks: the ones that are really there count
        division_ = static_cast<int>(header.number(2));
        if (!header.ok || division_ == 0) return makeError("bad_file", "The header of this MIDI file is damaged.");
        if (format > 1) return makeError("unsupported_format", "This MIDI file has format " + std::to_string(format) + (format == 2 ? ", a collection of separate patterns." : "."), "Save it as format 0 or 1.");
        if ((division_ & 0x8000) != 0)
            return makeError("unsupported_format", "This MIDI file counts time in film frames (SMPTE, " + std::to_string(256 - (division_ >> 8)) + " per second) instead of beats, so its notes cannot be placed in bars.", "Export it again with a resolution in ticks per beat.");

        while (in.left() >= 8) {
            const auto type = in.take(4);
            const std::size_t size = in.number(4);
            const auto data = in.take(size);
            if (type == "MTrk") track(data, !in.ok);
        }
        if (tracks_.empty()) return makeError("bad_file", "There are no tracks in this MIDI file.");
        assemble();
        return std::move(file_);
    }

private:
    void warn(std::string text) { file_.warnings.push_back(std::move(text)); }

    void track(std::string_view data, bool cut) {
        SourceTrack& t = tracks_.emplace_back();
        const std::string name = "Track " + std::to_string(tracks_.size());
        Cursor in{data};
        const std::int64_t longest = edit::kMaxPosition / kTicksPerBeat * division_;
        std::int64_t time = 0;
        Tick end = 0;                                   // position of the last event that made sense
        int status = 0;
        bool ended = false;
        while (!ended && in.ok && in.left() > 0) {
            time += in.variable();
            if (in.ok && time > longest) {
                warn(name + " goes on after beat " + edit::beatsText(edit::kMaxPosition) + ", what comes there was left out.");
                break;
            }
            const Tick now = (time * kTicksPerBeat + division_ / 2) / division_;
            const int first = in.byte();
            if (first == 0xFF) {
                const int type = in.byte();
                const std::size_t size = in.variable();
                const auto text = in.take(size);
                if (in.ok) meta(t, type, text, now);
                ended = type == 0x2F;
            } else if (first == 0xF0 || first == 0xF7) {
                const std::size_t size = in.variable();
                in.take(size);
            } else {
                // A byte below 128 is data already: the status byte is the same as before.
                if (first >= 128) status = first;
                const int type = status >> 4, a = first >= 128 ? in.byte() : first;
                const int b = type == 0xC || type == 0xD ? 0 : in.byte();
                if (type < 8 || type > 14 || a > 127 || b > 127) in.ok = false;
                if (in.ok) message(t.strands[t.port * 16 + (status & 15)], type, a, b, now);
            }
            if (in.ok) end = now;
        }
        if (cut && !ended) warn("The file ends in the middle of track " + std::to_string(tracks_.size()) + ", at beat " + edit::beatsText(end) + ".");
        else if (!in.ok) warn(name + " is damaged after beat " + edit::beatsText(end) + ", the rest of it was left out.");
        for (auto& [channel, s] : t.strands) endless_ += s.endAll(end);
    }

    void message(Strand& s, int type, int a, int b, Tick now) {
        if (type == 0x9 && b > 0) s.start(a, b, now);
        else if (type == 0x8 || type == 0x9) s.end(a, now);
        else if (type == 0xA) ++keyPressures_;
        else if (type == 0xC) s.control(kProgram, a, now);
        else if (type == 0xD) s.control(ControlPoint::pressure, a, now);
        else if (type == 0xE) s.control(ControlPoint::pitchBend, (b << 7) | a, now);
        else if (a == 121) s.reset(now);
        else if (a == 122) return;                      // connects a keyboard with its own sounds
        else if (a >= 120) s.endAll(now);
        else if (a != 0 && a != 32) s.control(a, b, now);       // these choose a bank, which is something else in every device
    }

    void meta(SourceTrack& t, int type, std::string_view data, Tick now) {
        const auto at = [&](std::size_t i) { return static_cast<int>(static_cast<unsigned char>(data[i])); };
        if (type == 0x03 && t.name.empty()) {
            t.name = textOf(data);
        } else if (type == 0x04 && t.instrument.empty()) {
            t.instrument = textOf(data);
        } else if (type == 0x06 || type == 0x07) {      // marker, cue point
            Marker m;
            m.pos = now;
            m.name = textOf(data);
            if (!m.name.empty()) file_.markers.push_back(std::move(m));
        } else if (type == 0x21 && data.size() >= 1) {
            t.port = at(0) & 127;
        } else if (type == 0x51 && data.size() >= 3) {
            const int microseconds = (at(0) << 16) | (at(1) << 8) | at(2);
            if (microseconds > 0) tempo_.push_back({now, roundTo(60.0e6 / microseconds, 3)});
        } else if (type == 0x58 && data.size() >= 2) {
            if (at(0) > 0 && at(1) <= 5) meters_.push_back({now, at(0), 1 << at(1)});
        } else if (type == 0x59 && data.size() >= 2) {
            const int fifths = static_cast<signed char>(data[0]);
            const bool minor = at(1) == 1;
            if (std::abs(fifths) > 7 || (file_.key && keyPos_ <= now)) return;
            file_.key = Key{static_cast<int>(floorMod(fifths * 7 + (minor ? 9 : 0), 12)), minor ? "minor" : "major"};
            keyPos_ = now;
        }
    }

    // In order, beginning at 0, without entries that change nothing.
    template <class T, class Same>
    static std::vector<T> timeline(std::vector<T> found, Same&& same) {
        if (found.empty()) return {};
        std::stable_sort(found.begin(), found.end(), [](const T& a, const T& b) { return a.pos < b.pos; });
        std::vector<T> out{T{}};
        for (std::size_t i = 0; i < found.size(); ++i) {
            if (i + 1 < found.size() && found[i + 1].pos == found[i].pos) continue;
            if (found[i].pos == 0) out.front() = found[i];
            else if (!same(out.back(), found[i])) out.push_back(found[i]);
        }
        return out;
    }

    void assemble() {
        file_.tempo = timeline(std::move(tempo_), [](const TempoPoint& a, const TempoPoint& b) { return a.bpm == b.bpm; });
        file_.meters = timeline(std::move(meters_), [](const Meter& a, const Meter& b) { return a.num == b.num && a.den == b.den; });
        Project rules = Project::createEmpty();         // knows the limits of tempo, and that meters change on bar lines
        rules.tempo = file_.tempo;
        rules.meters = file_.meters;
        rules.normalise();
        if (!file_.tempo.empty()) file_.tempo = rules.tempo;
        if (!file_.meters.empty()) file_.meters = rules.meters;
        std::stable_sort(file_.markers.begin(), file_.markers.end(), [](const Marker& a, const Marker& b) { return a.pos < b.pos; });

        // Strictly a channel is one instrument, whatever track its messages are in. In practice many programs put
        // all tracks on channel 1 and mean different instruments. So the controllers of a track count for its own
        // notes, unless it has none on that channel: such a track sets up the others. A track without any program
        // takes the one that others have chosen for the channel.
        std::map<int, std::vector<ControlPoint>> shared, programs;
        for (const auto& t : tracks_)
            for (const auto& [channel, s] : t.strands) {
                if (s.notes.empty()) shared[channel].insert(shared[channel].end(), s.controls.begin(), s.controls.end());
                std::copy_if(s.controls.begin(), s.controls.end(), std::back_inserter(programs[channel]), [](const ControlPoint& c) { return c.kind == kProgram; });
            }
        for (const auto& t : tracks_) {
            std::vector<MidiPart> parts;
            for (const auto& [channel, s] : t.strands) {
                if (s.notes.empty()) continue;
                std::vector<ControlPoint> controls = shared[channel];
                controls.insert(controls.end(), s.controls.begin(), s.controls.end());
                if (std::none_of(controls.begin(), controls.end(), [](const ControlPoint& c) { return c.kind == kProgram; }))
                    controls.insert(controls.begin(), programs[channel].begin(), programs[channel].end());
                std::stable_sort(controls.begin(), controls.end(), [](const ControlPoint& a, const ControlPoint& b) { return a.pos < b.pos; });
                split(parts, channel, s.notes, controls);
            }
            if (parts.size() == 1) parts.front().name = t.name.empty() ? t.instrument : t.name;
            file_.parts.insert(file_.parts.end(), std::make_move_iterator(parts.begin()), std::make_move_iterator(parts.end()));
            if (&t == &tracks_.front() && parts.size() != 1) file_.name = t.name;       // otherwise it is the name of the part
        }

        if (endless_ > 0) warn(std::to_string(endless_) + (endless_ == 1 ? " note has no end in the file. It lasts" : " notes have no end in the file. They last") + " until the end of the track now.");
        if (keyPressures_ > 0) warn("The pressure of single keys (polyphonic aftertouch) was left out.");
    }

    // One part for each program that the channel plays.
    static void split(std::vector<MidiPart>& parts, int channel, const std::vector<Note>& notes, const std::vector<ControlPoint>& controls) {
        MidiPart blank;
        blank.channel = channel + 1;
        blank.drums = channel % 16 == kDrumChannel;
        blank.bendRange = bendRangeOf(controls);
        std::copy_if(controls.begin(), controls.end(), std::back_inserter(blank.controls), [](const ControlPoint& c) { return c.kind != kProgram; });

        const std::size_t before = parts.size();
        auto next = controls.begin();
        int program = -1;
        for (const Note& n : notes) {
            for (; next != controls.end() && next->pos <= n.start; ++next)
                if (next->kind == kProgram) program = next->value;
            auto part = std::find_if(parts.begin() + static_cast<std::ptrdiff_t>(before), parts.end(), [&](const MidiPart& p) { return p.program == program; });
            if (part == parts.end()) {
                part = parts.insert(parts.end(), blank);
                part->program = program;
            }
            part->notes.push_back(n);
        }
        for (std::size_t i = before; i < parts.size(); ++i) std::sort(parts[i].notes.begin(), parts[i].notes.end(), noteOrder);
    }

    MidiFile file_;
    int division_ = 0;                                  // ticks per beat of the file
    std::deque<SourceTrack> tracks_;
    std::vector<TempoPoint> tempo_;
    std::vector<Meter> meters_;
    Tick keyPos_ = 0;
    int endless_ = 0, keyPressures_ = 0;
};

// ------------------------------------------------------------------------------------ into a song
void takeSettings(Project& p, const MidiFile& file, Tick at) {
    const TempoMap before(p);
    const auto replace = [&](auto& own, const auto& list) {
        if (list.empty()) return;
        own.erase(std::find_if(own.begin(), own.end(), [&](const auto& e) { return e.pos >= at; }), own.end());
        for (auto entry : list) {
            entry.pos += at;
            own.push_back(entry);
        }
    };
    replace(p.tempo, file.tempo);
    replace(p.meters, file.meters);
    if (file.key) p.key = *file.key;
    p.normalise();
    edit::keepAudioDurations(p, before);
}

Tick endOf(const std::vector<Note>& notes) {
    Tick end = 0;
    for (const auto& n : notes) end = std::max(end, n.end());
    return end;
}

// The values of one controller while a part plays, as a setting of the mixer. When it changes on the way, the
// track gets automation with a step for every change.
Result<void> takeMixer(Project& p, TrackId id, const MidiPart& part, Tick at, int kind, double Track::* setting, const char* param, double (*convert)(int)) {
    const Tick first = part.notes.front().start, end = endOf(part.notes);
    std::vector<AutomationPoint> points{{at + first, convert(neutralValue(kind)), 0.0, true}};
    for (const auto& c : part.controls) {
        if (c.kind != kind || c.pos >= end) continue;
        const double value = convert(c.value);
        if (c.pos <= first) {
            points.front().value = value;
        } else {
            if (points.back().pos == at + c.pos && points.size() > 1) points.pop_back();
            if (points.back().value != value) points.push_back({at + c.pos, value, 0.0, true});
        }
    }
    p.editTrack(id)->*setting = points.front().value;
    if (points.size() == 1) return {};
    const auto lane = edit::ensureLane(p, id, {{}, param});
    if (!lane) return lane.error();
    p.editLane(*lane)->points = std::move(points);
    return {};
}

// The notes of a part between two bar lines, and the controllers without volume and pan.
MidiContent contentOf(const MidiPart& part, Tick from, Tick to) {
    MidiContent content;
    content.notes = part.notes;
    for (auto& n : content.notes) n.start -= from;
    std::vector<ControlPoint> controls;
    std::copy_if(part.controls.begin(), part.controls.end(), std::back_inserter(controls), [](const ControlPoint& c) { return c.kind != kVolume && c.kind != kPan; });
    for (const auto& c : edit::controlsInForce(controls, from))
        if (c.value != neutralValue(c.kind) || isParameterMessage(c.kind)) content.controls.push_back({0, c.kind, c.value});
    for (const auto& c : controls)
        if (c.pos > from && c.pos < to) content.controls.push_back({c.pos - from, c.kind, c.value});
    return content;
}

// ------------------------------------------------------------------------------------ out of a song
// Makes every second 16th note late, as the engine does. The time within each eighth is stretched and squeezed,
// so that notes between the 16ths and the ends of notes follow.
Tick swung(Tick at, double swing) {
    if (swing <= 0.0) return at;
    constexpr double half = static_cast<double>(kTicks16th);
    const Tick cell = floorDiv(at, 2 * kTicks16th) * 2 * kTicks16th;
    const double x = static_cast<double>(at - cell), late = half * (1.0 + 0.5 * swing);
    return cell + static_cast<Tick>(std::llround(x < half ? x * late / half : late + (x - half) * (2.0 * half - late) / half));
}

MidiPart partOf(const Track& track, double swing) {
    MidiPart part;
    part.name = track.name;
    std::vector<const Clip*> clips;
    for (const auto& clip : track.clips) {
        if (clip->muted) continue;
        clips.push_back(&*clip);
        visitClipNotes(*clip, [&](const Note& note, Tick at, Tick length) {
            if (note.muted || note.chance == 0) return;
            Note n = note;
            n.id = {};
            n.chance = 100;
            n.start = swung(at, swing);
            n.length = std::max<Tick>(1, swung(at + length, swing) - n.start);
            part.notes.push_back(n);
        });
    }
    std::sort(part.notes.begin(), part.notes.end(), noteOrder);

    part.controls = edit::playedControls(clips);
    for (auto& c : part.controls) c.pos = swung(c.pos, swing);
    // The clips have the last word on volume and pan.
    const auto isInClips = [&](int kind) {
        return std::any_of(clips.begin(), clips.end(), [&](const Clip* clip) {
            const auto& all = clip->midi->controls;
            return std::any_of(all.begin(), all.end(), [&](const ControlPoint& c) { return c.kind == kind; });
        });
    };
    for (const auto& [kind, value] : {std::pair(kPan, fromPan(track.pan)), std::pair(kVolume, dbToVolume(track.volumeDb))})
        if (value != neutralValue(kind) && !isInClips(kind)) part.controls.insert(part.controls.begin(), ControlPoint{0, kind, value});
    return part;
}

// ----------------------------------------------------------------------------------------- writing
void putNumber(std::string& out, std::uint32_t value, int bytes) {
    while (bytes-- > 0) out += static_cast<char>((value >> (8 * bytes)) & 255u);
}

void putVariable(std::string& out, std::uint32_t value) {
    for (int shift = 21; shift > 0; shift -= 7)
        if ((value >> shift) != 0) out += static_cast<char>(((value >> shift) & 127u) | 128u);
    out += static_cast<char>(value & 127u);
}

// Collects the events of one track, in any order.
class TrackWriter {
public:
    enum class Rank { ends, values, begins };           // the order at one position

    void add(Tick pos, Rank rank, std::initializer_list<int> bytes) {
        std::string s;
        for (const int b : bytes) s += static_cast<char>(b);
        entries_.push_back({std::max<Tick>(0, pos), rank, std::move(s)});
    }
    void meta(Tick pos, int type, std::string_view data) {
        std::string s{'\xFF', static_cast<char>(type)};
        putVariable(s, static_cast<std::uint32_t>(data.size()));
        entries_.push_back({std::max<Tick>(0, pos), Rank::values, s.append(data)});
    }

    std::string chunk() {
        std::stable_sort(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) { return a.pos != b.pos ? a.pos < b.pos : a.rank < b.rank; });
        entries_.push_back({entries_.empty() ? 0 : entries_.back().pos, Rank::ends, std::string("\xFF\x2F\0", 3)});
        std::string data;
        Tick now = 0;
        for (const Entry& e : entries_) {
            static constexpr Tick longest = 0x0FFFFFFF;                         // that a delay can be; empty texts bridge longer ones
            for (; e.pos - now > longest; now += longest) {
                putVariable(data, static_cast<std::uint32_t>(longest));
                data += std::string("\xFF\x01\0", 3);
            }
            putVariable(data, static_cast<std::uint32_t>(e.pos - now));
            data += e.bytes;
            now = e.pos;
        }
        std::string out = "MTrk";
        putNumber(out, static_cast<std::uint32_t>(data.size()), 4);
        return out + data;
    }

private:
    struct Entry {
        Tick pos;
        Rank rank;
        std::string bytes;
    };
    std::vector<Entry> entries_;
};

using Rank = TrackWriter::Rank;

void writeTempo(TrackWriter& out, const MidiFile& file) {
    const auto put = [&](Tick pos, double bpm) {
        std::string data;
        putNumber(data, static_cast<std::uint32_t>(std::lround(std::clamp(60.0e6 / std::max(bpm, 0.001), 1.0, 16777215.0))), 3);
        out.meta(pos, 0x51, data);
    };
    const TempoMap time(file.tempo, file.meters);
    for (std::size_t i = 0; i < file.tempo.size(); ++i) {
        const TempoPoint& t = file.tempo[i];
        const Tick length = t.ramp && i + 1 < file.tempo.size() ? file.tempo[i + 1].pos - t.pos : 0;
        if (length <= 0) put(t.pos, t.bpm);
        const Tick step = std::max<Tick>(kTicks16th, length / 4096);
        for (Tick from = t.pos; from < t.pos + length; from += step) {
            const Tick to = std::min(from + step, t.pos + length);
            put(from, 60.0 * ticksToBeats(to - from) / (time.ticksToSeconds(static_cast<double>(to)) - time.ticksToSeconds(static_cast<double>(from))));
        }
    }
}

void writeKey(TrackWriter& out, const Key& key) {
    const ScaleDef* scale = findScale(key.scale);
    if (!scale) return;
    const auto has = [&](int step) { return std::find(scale->steps.begin(), scale->steps.end(), step) != scale->steps.end(); };
    const bool minor = has(3) && !has(4);
    const int sharps = static_cast<int>(floorMod((key.root + (minor ? 3 : 0)) * 7, 12));
    out.meta(0, 0x59, std::string{static_cast<char>(sharps > 6 ? sharps - 12 : sharps), static_cast<char>(minor ? 1 : 0)});
}

std::string writePart(const MidiPart& part) {
    TrackWriter out;
    const int channel = (std::max(1, part.channel) - 1) % 16, port = (std::max(1, part.channel) - 1) / 16;
    if (!part.name.empty()) out.meta(0, 0x03, part.name);
    if (port > 0) out.meta(0, 0x21, std::string(1, static_cast<char>(port & 127)));
    if (part.program >= 0) out.add(0, Rank::values, {0xC0 | channel, part.program & 127});
    const auto control = [&](Tick pos, int kind, int value) { out.add(pos, Rank::values, {0xB0 | channel, kind & 127, std::clamp(value, 0, 127)}); };
    if (part.bendRange != 2 && bendRangeOf(part.controls) != part.bendRange)
        for (const auto& [kind, value] : {std::pair(101, 0), std::pair(100, 0), std::pair(6, part.bendRange)}) control(0, kind, value);
    for (const auto& c : part.controls) {
        const int bend = std::clamp(c.value, 0, 16383);
        if (c.kind == ControlPoint::pitchBend) out.add(c.pos, Rank::values, {0xE0 | channel, bend & 127, bend >> 7});
        else if (c.kind == ControlPoint::pressure) out.add(c.pos, Rank::values, {0xD0 | channel, std::clamp(c.value, 0, 127)});
        else control(c.pos, c.kind, c.value);
    }

    MidiContent content;
    content.notes = part.notes;
    for (auto& n : content.notes) {
        n.pitch = std::min<std::uint8_t>(n.pitch, 127);
        n.length = std::max<Tick>(n.length, 1);
    }
    static_cast<void>(edit::removeOverlaps(content, {}));       // of all notes, which cannot fail
    for (const auto& n : content.notes) {
        out.add(n.start, Rank::begins, {0x90 | channel, n.pitch, std::clamp<int>(n.velocity, 1, 127)});
        out.add(n.end(), Rank::ends, {0x80 | channel, n.pitch, 64});
    }
    return out.chunk();
}

}  // namespace

std::string gmName(int program, bool drums, bool chinese) {
    if (drums) return chinese ? "鼓" : "Drums";
    if (program < 0 || program > 127) return {};
    const SoundName& name = kSounds[static_cast<std::size_t>(program)];
    return chinese ? name.zh : name.en;
}

Result<MidiFile> midiFileFromBytes(std::string_view bytes) { return Reader().run(bytes); }

Result<std::vector<TrackId>> addMidiFile(Project& project, const MidiFile& file, const MidiImport& options) {
    if (options.at < 0 || options.at > edit::kMaxPosition) return makeError("out_of_range", "A MIDI file cannot be added at beat " + edit::beatsText(options.at) + ".", "Positions go from 0 to " + edit::beatsText(edit::kMaxPosition) + " beats.");
    Project p = project;                                // stays as it is when something goes wrong
    if (options.settings) takeSettings(p, file, options.at);
    if (options.markers)
        for (const auto& m : file.markers)
            if (const auto r = edit::addMarker(p, options.at + m.pos, m.name); !r) return r.error();

    const TempoMap bars(file.tempo, file.meters);
    std::vector<TrackId> tracks;
    std::unordered_set<std::string> names;
    for (const auto& part : file.parts) {
        if (part.notes.empty()) continue;
        std::string name = part.name.empty() ? gmName(part.program, part.drums, options.chinese) : part.name;
        if (name.empty()) name = edit::defaultTrackName(p, TrackType::instrument, options.chinese);
        std::string unique = name;
        for (int number = 2; !names.insert(unique).second; ++number) unique = name + " " + std::to_string(number);

        edit::NewTrack track;
        track.name = unique;
        track.index = options.index < 0 ? -1 : options.index + static_cast<int>(tracks.size());
        track.parent = options.parent;
        const auto id = edit::addTrack(p, track);
        if (!id) return id.error();
        tracks.push_back(*id);
        if (options.devices)
            for (Device& d : options.devices(part)) {
                d.id = p.makeId<DeviceId>();
                p.editTrack(*id)->devices.emplace_back(std::move(d));
            }
        if (const auto r = takeMixer(p, *id, part, options.at, kVolume, &Track::volumeDb, "volume", volumeToDb); !r) return r.error();
        if (const auto r = takeMixer(p, *id, part, options.at, kPan, &Track::pan, "pan", toPan); !r) return r.error();

        const Tick from = bars.barStart(bars.barIndexAt(part.notes.front().start)), to = bars.barStart(bars.barIndexAt(endOf(part.notes) - 1) + 1);
        Clip clip;
        clip.name = unique;
        clip.start = options.at + from;
        clip.length = to - from;
        clip.midi = Cow<MidiContent>(contentOf(part, from, to));
        if (const auto r = edit::placeClip(p, *id, std::move(clip)); !r) return r.error();
    }
    project = std::move(p);
    return tracks;
}

Result<MidiFile> midiFileFromProject(const Project& project, const MidiExport& options) {
    std::unordered_set<TrackId> chosen;
    for (const TrackId id : options.tracks) {
        const auto track = edit::requireTrack(project, id);
        if (!track) return track.error();
        if ((*track)->type != TrackType::instrument && (*track)->type != TrackType::group)
            return makeError("wrong_type", id.str() + " \"" + (*track)->name + "\" has no notes.", "Choose instrument tracks, or groups that contain some.");
        chosen.insert(id);
    }
    // A group stands for everything in it, and so does its mute button.
    const auto isIn = [&](const Track& track, auto&& test) {
        const Track* t = &track;
        for (std::size_t depth = 0; t && depth <= project.tracks.size(); ++depth) {
            if (test(*t)) return true;
            t = t->parent ? project.findTrack(t->parent) : nullptr;
        }
        return false;
    };

    MidiFile file;
    file.name = project.name;
    file.tempo = project.tempo;
    file.meters = project.meters;
    file.key = project.key;
    for (const auto& m : project.markers) {
        file.markers.emplace_back();
        file.markers.back().pos = m.pos;
        file.markers.back().length = m.length;
        file.markers.back().name = m.name;
    }
    int melodic = 0;
    for (const auto& t : project.tracks) {
        if (t->type != TrackType::instrument) continue;
        if (chosen.empty() ? isIn(*t, [](const Track& x) { return x.mute; }) : !isIn(*t, [&](const Track& x) { return chosen.count(x.id) != 0; })) continue;
        MidiPart part = partOf(*t, options.swing ? project.swing : 0.0);
        if (part.notes.empty()) continue;
        if (options.sound) options.sound(*t, part);
        // Every instrument has a channel of its own, and leaves out the one for drums. After fifteen of them the
        // next port begins.
        const int place = part.drums ? kDrumChannel : melodic / 15 * 16 + (melodic % 15 < kDrumChannel ? melodic % 15 : melodic % 15 + 1);
        part.channel = place + 1;
        melodic += part.drums ? 0 : 1;
        file.parts.push_back(std::move(part));
    }
    return file;
}

std::string midiFileToBytes(const MidiFile& file) {
    TrackWriter song;
    if (!file.name.empty()) song.meta(0, 0x03, file.name);
    writeTempo(song, file);
    for (const auto& m : file.meters) {
        int power = 0;
        while (power < 5 && (1 << power) < m.den) ++power;
        song.meta(m.pos, 0x58, std::string{static_cast<char>(m.num), static_cast<char>(power), static_cast<char>(96 >> power), 8});     // 96: the metronome clicks once per beat
    }
    if (file.key) writeKey(song, *file.key);
    for (const auto& m : file.markers) song.meta(m.pos, 0x06, m.name);

    std::string out = "MThd";
    putNumber(out, 6, 4);
    putNumber(out, 1, 2);                               // format
    putNumber(out, static_cast<std::uint32_t>(file.parts.size() + 1), 2);
    putNumber(out, static_cast<std::uint32_t>(kTicksPerBeat), 2);
    out += song.chunk();
    for (const auto& part : file.parts) out += writePart(part);
    return out;
}

}  // namespace bitlody
