#include "ui/song/DragItems.h"

#include "api/ErrorText.h"
#include "core/Edit.h"
#include "core/TempoMap.h"
#include "engine/Engine.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui {

namespace {

juce::File fileFrom(const Json& path) { return path.is_string() ? juce::File(toJuce(path.get<std::string>())) : juce::File(); }

std::vector<juce::File> filesOf(const DragItem& item) {
    std::vector<juce::File> files;
    if (const auto it = item.data.find("paths"); it != item.data.end())
        for (const auto& p : *it) files.push_back(fileFrom(p));
    else if (const auto one = item.data.find("path"); one != item.data.end()) files.push_back(fileFrom(*one));
    return files;
}

bool isAudio(const juce::File& file) {
    const auto patterns = juce::StringArray::fromTokens(MediaPool::supportedPatterns(), ";", {});
    return std::any_of(patterns.begin(), patterns.end(), [&](const juce::String& p) { return file.getFileName().matchesWildcard(p.trim(), true); });
}
bool isMidi(const juce::File& file) { return file.hasFileExtension("mid;midi"); }

std::vector<juce::File> audioFilesOf(const DragItem& item) {
    auto files = filesOf(item);
    files.erase(std::remove_if(files.begin(), files.end(), [](const juce::File& f) { return !isAudio(f); }), files.end());
    return files;
}

std::vector<DeviceId> devicesOf(const DragItem& item) {
    std::vector<DeviceId> ids;
    if (const auto it = item.data.find("devices"); it != item.data.end())
        for (const auto& d : *it)
            if (const auto id = DeviceId::parse(d.is_string() ? d.get<std::string>() : std::string())) ids.push_back(*id);
    return ids;
}

DeviceKind roleOf(DragContent content) { return content == DragContent::instrument ? DeviceKind::instrument : content == DragContent::noteEffect ? DeviceKind::noteEffect : DeviceKind::audioEffect; }

void complain(UiContext& ui, const Error& e) {
    if (ui.overlay != nullptr) ui.overlay->toast(errorText(e, ui.chinese), Overlay::Tone::error);
}

// Hands over the description of the audio, with an id when it is in the song already. Other files are copied
// into the folder of the song first, which takes a moment: then `done` is called later.
void importAudio(UiContext& ui, const DragItem& item, std::function<void(const std::vector<Media>&)> done) {
    if (const auto it = item.data.find("media"); it != item.data.end() && it->is_string()) {
        const auto id = MediaId::parse(it->get<std::string>());
        if (const Media* m = id ? ui.project().findMedia(*id) : nullptr) done({*m});
        return;
    }
    struct Arrived { std::vector<Media> media; std::vector<Error> problems; };
    const auto arrived = std::make_shared<Arrived>();
    UiContext* u = &ui;
    MediaPool* pool = &ui.engine().media();
    ui.inBackground([pool, arrived, files = audioFilesOf(item)] {
        for (const auto& f : files) {
            auto m = pool->import(f);
            if (m) arrived->media.push_back(std::move(*m));
            else arrived->problems.push_back(m.error());
        }
    }, [u, arrived, done = std::move(done)] {
        for (const auto& e : arrived->problems) complain(*u, e);
        if (!arrived->media.empty()) done(arrived->media);
    });
}

// The id of a file in this song, adding it to the list when it is new.
MediaId enlist(Project& p, Media media) {
    if (!media.id) {
        media.id = p.makeId<MediaId>();
        p.media.push_back(media);
    }
    return media.id;
}

Result<ClipId> placeAudio(Project& p, TrackId track, const Media& media, Tick at) {
    edit::NewAudioClip clip;
    clip.media = enlist(p, media);
    clip.start = at;
    return edit::addAudioClip(p, track, clip);
}

void show(UiContext& ui, TrackId track, ClipId clip = {}) {
    auto& e = ui.editor();
    e.track = track;
    if (clip) {
        e.clip = clip;
        e.clips = {clip};
    }
    e.notify();
}

DragItem make(const char* kind, Json data, std::string label, std::string icon, Color color) {
    DragItem item;
    item.kind = kind;
    item.data = std::move(data);
    item.label = std::move(label);
    item.icon = std::move(icon);
    item.color = color;
    return item;
}

}  // namespace

// ------------------------------------------------------------------------------------------ sources
DragItem deviceDrag(const UiContext& ui, const DeviceSpec& spec, const std::string& preset) {
    Json data = {{"device", spec.type}, {"role", toString(spec.kind)}};
    std::string label = ui.tr(spec.name, spec.nameZh);
    if (!preset.empty()) {
        data["preset"] = preset;
        const auto it = std::find_if(spec.presets.begin(), spec.presets.end(), [&](const DevicePreset& p) { return p.name == preset; });
        label = it != spec.presets.end() ? ui.tr(it->name, it->nameZh) : preset;
    }
    return make("device", std::move(data), std::move(label), spec.icon, ui.theme->accent);
}

DragItem pluginDrag(const UiContext& ui, const PluginInfo& plugin) {
    const DeviceKind kind = plugin.isInstrument ? DeviceKind::instrument : plugin.isNoteEffect ? DeviceKind::noteEffect : DeviceKind::audioEffect;
    return make("device", {{"device", plugin.ref.identifier}, {"role", toString(kind)}}, plugin.ref.name, "plug", ui.theme->accent);
}

DragItem chainDrag(UiContext& ui, const std::vector<DeviceId>& devices) {
    Json ids = Json::array();
    for (const auto id : devices) ids.push_back(id.str());
    const Track* owner = nullptr;
    const Device* first = devices.empty() ? nullptr : ui.project().findDevice(devices.front(), &owner);
    return make("chain", {{"devices", std::move(ids)}}, devices.size() == 1 && first ? deviceName(ui, *first) : std::to_string(devices.size()) + ui.tr(" devices", " 个设备"),
                first ? deviceIcon(*first) : "stack", owner ? ui.theme->track(owner->color).base : ui.theme->accent);
}

DragItem fileDrag(const UiContext& ui, const std::vector<juce::File>& files) {
    Json paths = Json::array();
    for (const auto& f : files) paths.push_back(fromJuce(f.getFullPathName()));
    const Json first = files.empty() ? Json(std::string()) : Json(fromJuce(files.front().getFullPathName()));
    return make("file", {{"path", first}, {"paths", std::move(paths)}}, files.size() == 1 ? fromJuce(files.front().getFileName()) : std::to_string(files.size()) + ui.tr(" files", " 个文件"),
                !files.empty() && isMidi(files.front()) ? "music-notes" : "file-audio", ui.theme->accent);
}

DragItem mediaDrag(UiContext& ui, MediaId id) {
    const Media* m = ui.project().findMedia(id);
    return make("media", {{"media", id.str()}}, m ? m->name : id.str(), "file-audio", ui.theme->accent);
}

DragContent contentOf(const DragItem& item) {
    if (item.kind == "device") {
        const auto role = item.data.value("role", std::string());
        return role == toString(DeviceKind::instrument) ? DragContent::instrument : role == toString(DeviceKind::noteEffect) ? DragContent::noteEffect : DragContent::audioEffect;
    }
    if (item.kind == "chain") return DragContent::chain;
    if (item.kind == "media") return DragContent::audio;
    if (item.kind != "file") return DragContent::other;
    const auto files = filesOf(item);
    if (std::any_of(files.begin(), files.end(), isAudio)) return DragContent::audio;
    if (std::any_of(files.begin(), files.end(), isMidi)) return DragContent::midi;
    return std::any_of(files.begin(), files.end(), [](const juce::File& f) { return f.hasFileExtension("bitlody"); }) ? DragContent::song : DragContent::other;
}

// ------------------------------------------------------------------------------------------ headers
bool canDropOnTrack(UiContext& ui, const DragItem& item, TrackId id) {
    const Track* t = ui.project().findTrack(id);
    if (!t) return false;
    const bool plays = t->type == TrackType::instrument;
    switch (contentOf(item)) {
        case DragContent::instrument:
        case DragContent::noteEffect: return plays;
        case DragContent::audioEffect: return true;
        case DragContent::audio: return plays || t->type == TrackType::audio;
        case DragContent::chain: {
            const auto ids = devicesOf(item);
            return !ids.empty() && std::all_of(ids.begin(), ids.end(), [&](DeviceId d) {
                const Device* device = ui.project().findDevice(d);
                if (!device) return false;
                const auto* spec = findDeviceSpec(device->type);
                const auto* plugin = spec ? nullptr : ui.engine().plugins().resolve(device->plugin);
                const bool effect = spec ? spec->kind == DeviceKind::audioEffect : plugin ? !plugin->isInstrument && !plugin->isNoteEffect : true;
                return effect || plays;
            });
        }
        case DragContent::midi:
        case DragContent::song:
        case DragContent::other: break;
    }
    return false;
}

bool dropOnTrack(UiContext& ui, const DragItem& item, TrackId id, DeviceId before) {
    if (!canDropOnTrack(ui, item, id)) return false;
    const DragContent content = contentOf(item);
    if (content == DragContent::chain) {
        const bool copy = juce::ModifierKeys::currentModifiers.isAltDown();
        for (const auto d : devicesOf(item)) {
            Json params = {{"device", d.str()}, {"to_track", id.str()}};
            if (before && !copy) params["before"] = before.str();
            if (!ui.run(copy ? "device_duplicate" : "device_move", params)) return false;
        }
        show(ui, id);
        return true;
    }
    if (content == DragContent::audio) {
        const Track* t = ui.project().findTrack(id);
        if (t->type == TrackType::audio) return dropOnTimeline(ui, item, id, static_cast<Tick>(std::llround(ui.engine().transport().tick)));
        UiContext* u = &ui;
        importAudio(ui, item, [u, id](const std::vector<Media>& media) {
            // One sample per track: the first file counts.
            const std::string label = u->tr("Load sample", "载入采样");
            MediaId used;
            u->doc().beginGroup(EditInfo(label));
            const bool loaded = u->edit(label, {}, [&](Project& p) { used = enlist(p, media.front()); })
                                && u->run("device_add", {{"track", id.str()}, {"device", "sampler"}, {"name", media.front().name}, {"state", {{"sample", used.str()}}}});
            if (loaded) {
                u->doc().endGroup();
                show(*u, id);
            } else {
                u->doc().cancelGroup();
            }
        });
        return true;
    }
    Json params = {{"track", id.str()}, {"device", item.data.value("device", std::string())}};
    if (const auto preset = item.data.value("preset", std::string()); !preset.empty()) params["preset"] = preset;
    if (before) params["before"] = before.str();
    if (!ui.run("device_add", params)) return false;
    show(ui, id);
    return true;
}

// ----------------------------------------------------------------------------------------- timeline
bool canDropOnTimeline(UiContext& ui, const DragItem& item, TrackId id) {
    const Track* t = ui.project().findTrack(id);
    if (!t) return false;
    return contentOf(item) == DragContent::audio ? t->type == TrackType::audio : canDropOnTrack(ui, item, id);
}

bool dropOnTimeline(UiContext& ui, const DragItem& item, TrackId id, Tick at) {
    if (!canDropOnTimeline(ui, item, id)) return false;
    if (contentOf(item) != DragContent::audio) return dropOnTrack(ui, item, id);
    UiContext* u = &ui;
    importAudio(ui, item, [u, id, at](const std::vector<Media>& media) {
        ClipId last;
        const auto placed = u->doc().edit({u->tr("Add audio", "放入音频")}, [&](Project& p) -> Result<void> {
            Tick pos = std::max<Tick>(0, at);
            for (const auto& m : media) {
                const auto clip = placeAudio(p, id, m, pos);
                if (!clip) return clip.error();
                last = *clip;
                pos = p.findClip(last)->end();
            }
            return {};
        });
        if (placed) show(*u, id, last);
        else complain(*u, placed.error());
    });
    return true;
}

bool canDropAsNewTrack(UiContext& /*ui*/, const DragItem& item) {
    const auto content = contentOf(item);
    return content == DragContent::instrument || content == DragContent::audio || content == DragContent::midi || content == DragContent::audioEffect;
}

bool dropAsNewTrack(UiContext& ui, const DragItem& item, TrackId before, Tick at) {
    if (!canDropAsNewTrack(ui, item)) return false;
    const DragContent content = contentOf(item);
    if (content == DragContent::midi) {
        for (const auto& f : filesOf(item))
            if (isMidi(f)) ui.run("midi_import", {{"path", fromJuce(f.getFullPathName())}, {"at", barBeat(ui.project(), at)}});
        return true;
    }
    if (content == DragContent::audio) {
        UiContext* u = &ui;
        importAudio(ui, item, [u, before, at](const std::vector<Media>& media) {
            TrackId track;
            ClipId clip;
            const auto placed = u->doc().edit({u->tr("Add audio", "放入音频")}, [&](Project& p) -> Result<void> {
                for (const auto& m : media) {
                    edit::NewTrack options;
                    options.type = TrackType::audio;
                    options.name = m.name;
                    options.index = p.trackIndex(before);
                    const auto t = edit::addTrack(p, options);
                    if (!t) return t.error();
                    const auto c = placeAudio(p, *t, m, std::max<Tick>(0, at));
                    if (!c) return c.error();
                    track = *t;
                    clip = *c;
                }
                return {};
            });
            if (placed) show(*u, track, clip);
            else complain(*u, placed.error());
        });
        return true;
    }
    // An instrument makes a track that plays it, an effect a return track that others can send to.
    std::string sound = item.data.value("device", std::string());
    if (const auto preset = item.data.value("preset", std::string()); !preset.empty()) sound += ": " + preset;
    Json params = {{"type", roleOf(content) == DeviceKind::instrument ? "instrument" : "return"}, {"sound", sound}, {"name", item.label}};
    if (before) params["before"] = before.str();
    return ui.run("track_add", params);
}

Tick previewLength(UiContext& ui, const DragItem& item, Tick at) {
    double seconds = 0.0;
    if (const auto it = item.data.find("media"); it != item.data.end() && it->is_string()) {
        const auto id = MediaId::parse(it->get<std::string>());
        if (const Media* m = id ? ui.project().findMedia(*id) : nullptr; m && m->sampleRate > 0) seconds = static_cast<double>(m->frames) / m->sampleRate;
    } else {
        for (const auto& f : audioFilesOf(item))
            if (const auto peaks = ui.engine().media().peaksForFile(f); peaks && peaks->sampleRate > 0) seconds += static_cast<double>(peaks->frames) / peaks->sampleRate;
    }
    if (seconds <= 0.0) return 0;
    const TempoMap map(ui.project());
    return static_cast<Tick>(std::llround(map.secondsToTicks(map.ticksToSeconds(static_cast<double>(at)) + seconds) - static_cast<double>(at)));
}

std::string barBeat(const Project& project, Tick at) {
    const TempoMap map(project);
    const int bar = map.barIndexAt(at);
    // A beat is what the lower number of the meter says.
    const double beat = ticksToBeats(at - map.barStart(bar)) * map.meterAt(at).den / 4.0 + 1.0;
    return std::to_string(bar + 1) + ":" + Json(roundTo(beat, 4)).dump();
}

}  // namespace bitlody::ui
