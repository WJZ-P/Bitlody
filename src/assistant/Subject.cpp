#include "assistant/Subject.h"

#include "assistant/Text.h"
#include "core/TempoMap.h"

#include <algorithm>
#include <charconv>
#include <iterator>
#include <tuple>
#include <utility>

namespace bitlody::assistant {

namespace {

constexpr const char* kKinds[] = {"track", "clip", "device", "bars", "notes"};

std::string inQuotes(const std::string& name) { return name.empty() ? std::string() : " \"" + shortened(name, 60) + "\""; }

std::string barsText(int first, int last, const char* dash) { return first == last ? std::to_string(first) : std::to_string(first) + dash + std::to_string(last); }

// The bars that a stretch of time touches.
std::pair<int, int> barsOf(const Project& song, Tick start, Tick end) {
    const TempoMap time(song);
    return {time.barIndexAt(start) + 1, time.barIndexAt(std::max(start, end - 1)) + 1};
}

Subject ofTrack(const Track& t) {
    Subject s;
    s.kind = Subject::Kind::track;
    s.id = t.id.str();
    s.name = t.name;
    s.line = "track " + s.id + inQuotes(t.name);
    return s;
}

Subject ofClip(const Project& song, const Clip& c, const Track& owner) {
    Subject s;
    s.kind = Subject::Kind::clip;
    s.id = c.id.str();
    s.name = c.name.empty() ? owner.name : c.name;
    std::tie(s.first, s.last) = barsOf(song, c.start, c.end());
    s.line = "clip " + s.id + inQuotes(c.name) + " on track " + owner.id.str() + inQuotes(owner.name) + ", bars " + barsText(s.first, s.last, "-");
    return s;
}

Subject ofDevice(const Device& d, const Track& owner) {
    Subject s;
    s.kind = Subject::Kind::device;
    s.id = d.id.str();
    s.name = d.name.empty() ? d.type : d.name;
    s.line = "device " + s.id + inQuotes(s.name) + " (" + d.type + ") on track " + owner.id.str() + inQuotes(owner.name);
    return s;
}

std::optional<Subject> ofBars(const Project& song, const std::string& range) {
    Tick start = 0, end = 0;
    const char *text = range.data(), *last = range.data() + range.size();
    const auto a = std::from_chars(text, last, start);
    if (a.ec != std::errc() || a.ptr == last || *a.ptr != '-') return std::nullopt;
    const auto b = std::from_chars(a.ptr + 1, last, end);
    if (b.ec != std::errc() || end <= start || start < 0) return std::nullopt;
    Subject s;
    s.kind = Subject::Kind::bars;
    s.id = "bars:" + range;
    std::tie(s.first, s.last) = barsOf(song, start, end);
    s.line = "bars " + barsText(s.first, s.last, "-") + " of the song";
    return s;
}

std::optional<Subject> ofNotes(const Project& song, const EditorState& editor, const std::string& clipId) {
    const auto id = ClipId::parse(clipId);
    const Track* owner = nullptr;
    const Clip* clip = id ? song.findClip(*id, &owner) : nullptr;
    if (!clip || editor.clip != *id || editor.notes.empty()) return std::nullopt;
    Subject s;
    s.kind = Subject::Kind::notes;
    s.id = "notes:" + clipId;
    s.name = clip->name.empty() ? owner->name : clip->name;
    std::string ids;
    Tick start = 0, end = 0;
    static constexpr int kMost = 60;
    for (const auto& n : clip->midi->notes) {
        if (!editor.isSelected(n.id)) continue;
        if (s.count == 0 || n.start < start) start = n.start;
        end = std::max(end, n.end());
        if (++s.count <= kMost) ids += " " + n.id.str();
    }
    if (s.count == 0) return std::nullopt;
    std::tie(s.first, s.last) = barsOf(song, std::max(clip->start, clip->start + start - clip->offset), std::max(clip->start + 1, clip->start + end - clip->offset));
    s.line = std::to_string(s.count) + (s.count == 1 ? " selected note" : " selected notes") + " in clip " + clipId + inQuotes(clip->name) + " on track " + owner->id.str() + inQuotes(owner->name) + ", bars "
             + barsText(s.first, s.last, "-") + ":" + ids + (s.count > kMost ? " and more" : "");
    return s;
}

}  // namespace

std::string Subject::label(bool chinese) const {
    if (kind == Kind::bars) return chinese ? "第 " + barsText(first, last, "–") + " 小节" : (first == last ? "Bar " : "Bars ") + barsText(first, last, "–");
    if (kind == Kind::notes) return chinese ? std::to_string(count) + " 个音符" : std::to_string(count) + (count == 1 ? " note" : " notes");
    return name.empty() ? id : name;
}

Json Subject::toJson() const {
    return {{"kind", kKinds[static_cast<std::size_t>(kind)]}, {"id", id}, {"name", name}, {"first", first}, {"last", last}, {"count", count}};
}

std::optional<Subject> Subject::fromJson(const Json& j) {
    Subject s;
    const auto* const kind = std::find(std::begin(kKinds), std::end(kKinds), textOf(j, "kind"));
    if (kind == std::end(kKinds)) return std::nullopt;
    s.kind = static_cast<Kind>(kind - std::begin(kKinds));
    s.id = textOf(j, "id");
    s.name = textOf(j, "name");
    s.first = static_cast<int>(numberOf(j, "first"));
    s.last = static_cast<int>(numberOf(j, "last"));
    s.count = static_cast<int>(numberOf(j, "count"));
    return s;
}

std::optional<Subject> subjectOf(const Project& song, const EditorState& editor, const std::string& id) {
    if (startsWith(id, "bars:")) return ofBars(song, id.substr(5));
    if (startsWith(id, "notes:")) return ofNotes(song, editor, id.substr(6));
    if (const auto track = TrackId::parse(id))
        if (const Track* t = song.findTrack(*track)) return ofTrack(*t);
    const Track* owner = nullptr;
    if (const auto clip = ClipId::parse(id))
        if (const Clip* c = song.findClip(*clip, &owner)) return ofClip(song, *c, *owner);
    if (const auto device = DeviceId::parse(id))
        if (const Device* d = song.findDevice(*device, &owner)) return ofDevice(*d, *owner);
    return std::nullopt;
}

std::vector<std::string> selectedSubjects(const Project& song, const EditorState& editor) {
    std::vector<std::string> ids;
    static constexpr std::size_t kMost = 4;         // more tags would push the text out of sight
    if (editor.rangeEnd > editor.rangeStart) ids.push_back("bars:" + std::to_string(editor.rangeStart) + "-" + std::to_string(editor.rangeEnd));
    if (editor.dock == DockTab::pianoRoll && ofNotes(song, editor, editor.clip.str())) {
        ids.push_back("notes:" + editor.clip.str());
        return ids;
    }
    if (editor.clips.size() > 1) {
        for (const ClipId clip : editor.clips)
            if (ids.size() < kMost && song.findClip(clip)) ids.push_back(clip.str());
        return ids;
    }
    if (song.findClip(editor.clip) && (editor.isSelected(editor.clip) || editor.dock == DockTab::pianoRoll || editor.dock == DockTab::stepGrid || editor.dock == DockTab::audioClip)) {
        ids.push_back(editor.clip.str());
        return ids;
    }
    if (editor.dock == DockTab::devices && song.findDevice(editor.device)) {
        ids.push_back(editor.device.str());
        return ids;
    }
    for (const TrackId track : editor.selectedTracks())
        if (ids.size() < kMost && song.findTrack(track)) ids.push_back(track.str());
    return ids;
}

std::vector<Subject> findSubjects(const Project& song, const EditorState& editor, const std::string& text, std::size_t most) {
    const std::string wanted = lowerCase(trimmed(text));
    std::vector<std::pair<int, Subject>> found;     // rank, thing
    const auto offer = [&](Subject s, int kind) {
        const std::string name = lowerCase(s.name);
        const auto at = name.find(wanted);
        if (at == std::string::npos && s.id != wanted) return;
        found.emplace_back((at == 0 || s.id == wanted ? 0 : 10) + kind, std::move(s));
    };
    for (const auto& t : song.tracks) offer(ofTrack(*t), 0);
    offer(ofTrack(*song.master), 1);
    // The clips and devices of the selected track, unless something is being looked for.
    for (const auto& t : song.tracks) {
        if (wanted.empty() && !editor.isSelected(t->id)) continue;
        for (const auto& c : t->clips) offer(ofClip(song, *c, *t), 2);
        for (const auto& d : t->devices) offer(ofDevice(*d, *t), 3);
    }
    std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<Subject> out;
    for (auto& [rank, subject] : found) {
        if (out.size() >= most) break;
        out.push_back(std::move(subject));
    }
    return out;
}

}  // namespace bitlody::assistant
