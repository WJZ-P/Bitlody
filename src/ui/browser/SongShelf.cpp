#include "ui/browser/SongShelf.h"

#include "core/TempoMap.h"
#include "ui/View.h"
#include "ui/browser/Entry.h"
#include "ui/browser/Format.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <utility>

namespace bitlody::ui::browser {

namespace {

// Device states name samples by media id anywhere inside, see importSamples() of the commands.
void collect(const Json& value, std::set<MediaId>& out) {
    if (value.is_string()) {
        if (const auto id = MediaId::parse(value.get_ref<const std::string&>())) out.insert(*id);
    } else if (value.is_structured()) {
        for (const auto& v : value) collect(v, out);
    }
}

void collect(const Track& t, std::set<MediaId>& out) {
    if (t.frozenMedia) out.insert(t.frozenMedia);
    for (const auto& c : t.clips)
        if (c->type == ClipType::audio) out.insert(c->audio.media);
    for (const auto& d : t.devices) collect(*d->state, out);
}

TreeItem folder(std::string key, std::string text, std::string icon, Tint tint, std::size_t count) {
    TreeItem item;
    item.key = std::move(key);
    item.folder = true;
    item.row.text = std::move(text);
    item.row.icon = std::move(icon);
    item.row.iconTint = tint;
    item.row.detail = std::to_string(count);
    return item;
}

}  // namespace

std::set<MediaId> usedMedia(const Project& p) {
    std::set<MediaId> out;
    for (const auto& t : p.tracks) collect(*t, out);
    collect(*p.master, out);
    return out;
}

const std::set<MediaId>& SongShelf::used() const {
    if (const auto now = ui_.doc().snapshot(); now != usedOf_) {
        used_ = usedMedia(*now);
        usedOf_ = now;
    }
    return used_;
}

std::vector<MediaId> SongShelf::unused() const {
    std::vector<MediaId> out;
    const auto& used = this->used();
    for (const auto& m : ui_.project().media)
        if (used.count(m.id) == 0) out.push_back(m.id);
    return out;
}

bool SongShelf::isEmpty() const {
    const Project& p = ui_.project();
    return p.media.empty() && std::all_of(p.tracks.begin(), p.tracks.end(), [](const auto& t) { return t->clips.empty(); });
}

std::string SongShelf::summary() const {
    const auto files = ui_.project().media.size(), rest = unused().size();
    std::string text = counted(ui_, files, "audio file", "audio files", "个音频");
    if (rest > 0) text += " · " + std::to_string(rest) + ui_.tr(" unused", " 个未使用");
    return text;
}

std::optional<ListRow> SongShelf::rowOf(MediaId id) const {
    const Media* m = ui_.project().findMedia(id);
    if (m == nullptr) return std::nullopt;
    ListRow row;
    row.text = m->name.empty() ? m->file : m->name;
    row.icon = "file-audio";
    row.iconTint = Tint::track(6);
    row.detail = durationText(ui_, m->seconds());
    row.dim = used().count(id) == 0;
    return row;
}

std::optional<ListRow> SongShelf::rowOf(ClipId id) const {
    const Track* owner = nullptr;
    const Clip* c = ui_.project().findClip(id, &owner);
    if (c == nullptr) return std::nullopt;
    ListRow row;
    row.text = c->name.empty() ? owner->name : c->name;
    row.icon = c->type == ClipType::midi ? "music-notes-simple" : "waveform";
    row.iconTint = Tint::track(c->color >= 0 ? c->color : owner->color);
    row.dim = c->muted;
    return row;
}

std::vector<TreeItem> SongShelf::children(const std::string& key) {
    const Project& p = ui_.project();
    std::vector<TreeItem> out;
    if (key.empty()) {
        const auto rest = unused();
        if (p.media.size() > rest.size()) out.push_back(folder("group:media", ui_.tr("Audio files", "音频文件"), "folder.fill", Tint::track(6), p.media.size() - rest.size()));
        if (!rest.empty()) out.push_back(folder("group:unused", ui_.tr("Unused", "未使用"), "folder.fill", Tint(&Theme::textFaint), rest.size()));
        for (const auto& t : p.tracks)
            if (!t->clips.empty()) out.push_back(folder("group:track:" + t->id.str(), t->name, trackIcon(*t), Tint::track(t->color), t->clips.size()));
        return out;
    }
    if (key == "group:media" || key == "group:unused") {
        const bool wanted = key == "group:media";
        const auto& used = this->used();
        for (const auto& m : p.media)
            if ((used.count(m.id) > 0) == wanted) out.push_back({Entry{Entry::Kind::media, m.id.str(), {}}.key(), *rowOf(m.id), false});
        return out;
    }
    const Entry e = Entry::parse(key);
    static constexpr std::string_view kTrack = "track:";
    if (e.kind != Entry::Kind::group || e.id.compare(0, kTrack.size(), kTrack) != 0) return out;
    const auto id = TrackId::parse(std::string_view(e.id).substr(kTrack.size()));
    const Track* t = id ? p.findTrack(*id) : nullptr;
    if (t == nullptr) return out;
    const TempoMap map(p);
    for (const auto& c : t->clips) {
        out.push_back({Entry{Entry::Kind::clip, c->id.str(), {}}.key(), {}, false});
        ListRow& row = out.back().row;                      // like rowOf(ClipId), which would look for every clip in the whole song
        row.text = c->name.empty() ? t->name : c->name;
        row.icon = c->type == ClipType::midi ? "music-notes-simple" : "waveform";
        row.iconTint = Tint::track(c->color >= 0 ? c->color : t->color);
        row.dim = c->muted;
        const auto bar = std::to_string(map.barIndexAt(c->start) + 1);
        row.detail = ui_.chinese ? "第 " + bar + " 小节" : "bar " + bar;
    }
    return out;
}

bool SongShelf::looksSame(const Project& a, const Project& b) {
    if (a.tracks.size() != b.tracks.size() || a.media.size() != b.media.size()) return false;
    for (std::size_t i = 0; i < a.media.size(); ++i)
        if (a.media[i].id != b.media[i].id || a.media[i].name != b.media[i].name) return false;
    if (!a.master.same(b.master) && a.master->devices.size() != b.master->devices.size()) return false;
    for (std::size_t i = 0; i < a.tracks.size(); ++i) {
        if (a.tracks[i].same(b.tracks[i])) continue;
        const Track &x = *a.tracks[i], &y = *b.tracks[i];
        if (x.id != y.id || x.name != y.name || x.color != y.color || x.clips.size() != y.clips.size() || x.devices.size() != y.devices.size()) return false;
        for (std::size_t k = 0; k < x.clips.size(); ++k) {
            if (x.clips[k].same(y.clips[k])) continue;
            const Clip &c = *x.clips[k], &d = *y.clips[k];
            if (c.id != d.id || c.name != d.name || c.color != d.color || c.muted != d.muted || c.start != d.start || c.audio.media != d.audio.media) return false;
        }
        for (std::size_t k = 0; k < x.devices.size(); ++k)
            if (!x.devices[k].same(y.devices[k]) && !x.devices[k]->state.same(y.devices[k]->state)) return false;
    }
    return true;
}

}  // namespace bitlody::ui::browser
