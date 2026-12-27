#include "ui/statusbar/Facts.h"

#include "core/Music.h"
#include "core/TempoMap.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <unordered_set>
#include <vector>

namespace bitlody::ui::statusbar {

namespace {

constexpr const char* kDot = " · ";

std::string counted(const UiContext& ui, std::size_t n, const char* one, const char* many, const char* zh) { return std::to_string(n) + " " + (ui.chinese ? zh : n == 1 ? one : many); }

// "3:02", and "1:03:02" for very long songs
std::string clock(double seconds) {
    const auto all = static_cast<long long>(std::floor(std::max(0.0, seconds) + 0.5));
    char text[32];
    if (all >= 3600) std::snprintf(text, sizeof(text), "%lld:%02lld:%02lld", all / 3600, all / 60 % 60, all % 60);
    else std::snprintf(text, sizeof(text), "%lld:%02lld", all / 60, all % 60);
    return text;
}

// At most two decimals, and none that are zero: "3", "1.5", "0.25"
std::string plain(double value) {
    char text[32];
    std::snprintf(text, sizeof(text), "%.2f", value);
    std::string out = text;
    while (out.back() == '0') out.pop_back();
    if (out.back() == '.') out.pop_back();
    return out;
}

// A length as people count it: "4 bars", "1 bar 2 beats", "0.5 beats"
std::string lengthText(const UiContext& ui, const TempoMap& map, Tick start, Tick end) {
    const Tick bar = std::max<Tick>(1, map.barLengthAt(start)), beat = std::max<Tick>(1, bar / std::max(1, map.meterAt(start).num)), length = std::max<Tick>(0, end - start);
    const auto bars = static_cast<std::size_t>(length / bar);
    const std::string beats = plain(static_cast<double>(length % bar) / static_cast<double>(beat));
    std::string text;
    if (bars > 0) text = counted(ui, bars, "bar", "bars", "小节");
    if (beats != "0" || bars == 0) text += (text.empty() ? "" : " ") + beats + (beats == "1" ? ui.tr(" beat", " 拍") : ui.tr(" beats", " 拍"));
    return text;
}

std::string secondsText(const UiContext& ui, const TempoMap& map, Tick start, Tick end) {
    const double s = map.ticksToSeconds(static_cast<double>(end)) - map.ticksToSeconds(static_cast<double>(start));
    if (s >= 59.95) return clock(s);
    char text[32];
    std::snprintf(text, sizeof(text), "%.1f", s);
    return text + std::string(ui.tr(" s", " 秒"));
}

// Which ids are selected, for looking at every object of a large song just once.
template <class I>
class Picked {
public:
    explicit Picked(const std::vector<I>& ids) {
        std::uint32_t most = 0;
        for (const I id : ids) most = std::max(most, id.value);
        flags_.assign(static_cast<std::size_t>(most) + 1, false);
        for (const I id : ids) flags_[id.value] = true;
    }
    bool operator()(I id) const { return id.value < flags_.size() && flags_[id.value]; }

private:
    std::vector<bool> flags_;
};

struct Span {
    Tick start = std::numeric_limits<Tick>::max(), end = std::numeric_limits<Tick>::min();
    std::size_t count = 0;
    void add(Tick from, Tick to) {
        start = std::min(start, from);
        end = std::max(end, to);
        ++count;
    }
};

std::string selectedText(const UiContext& ui, std::size_t n, const char* one, const char* many, const char* zh) { return ui.chinese ? "已选 " + std::to_string(n) + " " + zh : counted(ui, n, one, many, zh) + " selected"; }

std::string notesText(const UiContext& ui, const Project& song, const EditorState& editor) {
    if (const auto& joint = editor.jointSelection(); !joint.empty()) {
        std::unordered_set<NoteId> unique;
        for (const auto& [id, notes] : joint) unique.insert(notes.begin(), notes.end());
        return selectedText(ui, unique.size(), "note", "notes", "个音符") + kDot + counted(ui, joint.size(), "clip", "clips", "个片段");
    }
    const Clip* clip = editor.clip ? song.findClip(editor.clip) : nullptr;
    if (clip == nullptr || clip->type != ClipType::midi || editor.notes.empty()) return {};
    const Picked<NoteId> picked(editor.notes);
    Span span;
    int low = 127, high = 0;
    for (const auto& n : clip->midi->notes) {
        if (!picked(n.id)) continue;
        span.add(n.start, n.end());
        low = std::min<int>(low, n.pitch);
        high = std::max<int>(high, n.pitch);
    }
    if (span.count == 0) return {};
    const Tick at = std::max<Tick>(0, clip->start - clip->offset + span.start);     // for the meter
    std::string text = selectedText(ui, span.count, "note", "notes", "个音符") + kDot + noteName(low);
    if (high > low) text += "–" + noteName(high);
    return text + kDot + lengthText(ui, TempoMap(song), at, at + span.end - span.start);
}

std::string clipsText(const UiContext& ui, const Project& song, const EditorState& editor) {
    if (editor.clips.empty()) return {};
    const Picked<ClipId> picked(editor.clips);
    Span span;
    for (const auto& t : song.tracks)
        for (const auto& c : t->clips)
            if (picked(c->id)) span.add(c->start, c->end());
    if (span.count == 0) return {};
    const TempoMap map(song);
    return selectedText(ui, span.count, "clip", "clips", "个片段") + kDot + lengthText(ui, map, span.start, span.end) + kDot + secondsText(ui, map, span.start, span.end);
}

std::string rangeText(const UiContext& ui, const Project& song, const EditorState& editor) {
    const Tick start = std::min(editor.rangeStart, editor.rangeEnd), end = std::max(editor.rangeStart, editor.rangeEnd);
    if (start == end) return {};
    const TempoMap map(song);
    return ui.tr("Range ", "选区 ") + map.format(start) + " – " + map.format(end) + kDot + lengthText(ui, map, start, end) + kDot + secondsText(ui, map, start, end);
}

}  // namespace

std::string songFacts(const UiContext& ui, const Project& song) {
    std::size_t clips = 0;
    for (const auto& t : song.tracks) clips += t->clips.size();
    return counted(ui, song.tracks.size(), "track", "tracks", "轨") + kDot + counted(ui, clips, "clip", "clips", "片段") + kDot + clock(TempoMap(song).ticksToSeconds(static_cast<double>(song.contentEnd())));
}

std::string songDetails(const UiContext& ui, const Project& song) {
    std::size_t notes = 0, devices = song.master->devices.size();
    for (const auto& t : song.tracks) {
        devices += t->devices.size();
        for (const auto& c : t->clips)
            if (c->type == ClipType::midi) notes += c->midi->notes.size();
    }
    const TempoMap map(song);
    const auto bars = static_cast<std::size_t>(song.contentEnd() > 0 ? map.barIndexAt(song.contentEnd() - 1) + 1 : 0);
    return counted(ui, bars, "bar", "bars", "小节") + kDot + counted(ui, notes, "note", "notes", "个音符") + kDot + counted(ui, devices, "device", "devices", "个乐器和效果器") + kDot
           + counted(ui, song.media.size(), "audio file", "audio files", "个音频文件");
}

std::string selectionFacts(const UiContext& ui, const Project& song, const EditorState& editor) {
    if (auto text = notesText(ui, song, editor); !text.empty()) return text;
    if (auto text = clipsText(ui, song, editor); !text.empty()) return text;
    if (auto text = rangeText(ui, song, editor); !text.empty()) return text;
    const auto tracks = editor.selectedTracks();
    return tracks.size() > 1 ? selectedText(ui, tracks.size(), "track", "tracks", "条轨道") : std::string();
}

}  // namespace bitlody::ui::statusbar
