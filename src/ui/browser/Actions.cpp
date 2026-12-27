#include "ui/browser/Actions.h"

#include "api/ErrorText.h"
#include "engine/Engine.h"
#include "ui/controls/TextField.h"
#include "ui/overlay/Shortcuts.h"
#include "ui/song/DragItems.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace bitlody::ui::browser {

namespace {

const char* showInFolderText(const UiContext& ui) {
#if JUCE_WINDOWS
    return ui.tr("Show in Explorer", "在资源管理器中显示");
#elif JUCE_MAC
    return ui.tr("Show in Finder", "在访达中显示");
#else
    return ui.tr("Show in the file manager", "在文件管理器中显示");
#endif
}

bool isSound(Entry::Kind k) { return k == Entry::Kind::device || k == Entry::Kind::preset || k == Entry::Kind::plugin; }

}  // namespace

// ---------------------------------------------------------------------------------- into the song
bool Actions::canLoad(const Entry& e) const { return isSound(e.kind) || e.kind == Entry::Kind::file || e.kind == Entry::Kind::media || e.kind == Entry::Kind::clip; }

// While the song plays the playhead is never exactly where somebody means it.
Tick Actions::playhead() const {
    const auto t = ui_.engine().transport();
    const auto at = std::max<Tick>(0, static_cast<Tick>(std::llround(t.tick)));
    return t.playing ? snapTick(at, kTicksPerBeat) : at;
}

std::optional<DragItem> Actions::drag(const std::vector<Entry>& entries) {
    // Instrument files must be validated for the target. They never become audio clips.
    if (std::any_of(entries.begin(), entries.end(), [](const Entry& entry) { return entry.instrumentFile(); })) return std::nullopt;
    std::vector<juce::File> files;
    for (const auto& e : entries)
        if (e.kind == Entry::Kind::file) files.push_back(fileOf(ui_, e));
    if (!files.empty()) return fileDrag(ui_, files);
    if (entries.empty()) return std::nullopt;
    const Entry& e = entries.front();
    if (!shelves_.presetProblem(e).empty()) return std::nullopt;
    if (isSound(e.kind)) return shelves_.catalogue.dragOf(e);
    if (e.kind == Entry::Kind::media)
        if (const auto id = MediaId::parse(e.id); id && ui_.project().findMedia(*id) != nullptr) return mediaDrag(ui_, *id);
    if (e.kind == Entry::Kind::clip) {
        // The audio of a clip can go anywhere. Notes cannot leave their clip this way.
        const auto id = ClipId::parse(e.id);
        const Clip* c = id ? ui_.project().findClip(*id) : nullptr;
        if (c != nullptr && c->type == ClipType::audio) return mediaDrag(ui_, c->audio.media);
    }
    return std::nullopt;
}

void Actions::put(const Entry& e, Where where) { putAll({e}, where); }

void Actions::putAll(const std::vector<Entry>& entries, Where where) {
    const auto item = drag(entries);
    if (!item) return;
    const TrackId selected = where == Where::master ? ui_.project().master->id : ui_.editor().track;
    const DragContent content = contentOf(*item);
    bool done = false;
    if (content == DragContent::audio) {
        const bool here = where == Where::best && canDropOnTimeline(ui_, *item, selected);
        done = here ? dropOnTimeline(ui_, *item, selected, playhead()) : dropAsNewTrack(ui_, *item, {}, playhead());
    } else if (content == DragContent::audioEffect || content == DragContent::noteEffect) {
        if (where == Where::newTrack) {
            done = dropAsNewTrack(ui_, *item, {}, 0);
        } else if (canDropOnTrack(ui_, *item, selected)) {
            done = dropOnTrack(ui_, *item, selected);
        } else if (ui_.overlay != nullptr) {
            const bool notes = content == DragContent::noteEffect;
            const Entry entry = entries.front();
            ui_.overlay->toast(notes ? ui_.tr("Select an instrument track first: this works on notes", "先选中一条乐器轨：它处理的是音符") : ui_.tr("Select the track it should go to first", "先选中要加效果的轨道"), Overlay::Tone::info,
                               notes ? "" : ui_.tr("Add to the master", "加到主输出"), notes ? std::function<void()>() : safely([this, entry] { put(entry, Where::master); }));
        }
    } else {
        done = where == Where::best && canDropOnTrack(ui_, *item, selected) ? dropOnTrack(ui_, *item, selected) : dropAsNewTrack(ui_, *item, {}, playhead());
    }
    if (!done) return;
    for (const auto& e : entries) shelves_.favourites.used(e);
}

void Actions::load(const Entry& e) {
    if (e.instrumentFile()) return useInstrument(e);
    if (const auto problem = shelves_.presetProblem(e); !problem.empty()) {
        if (ui_.overlay) ui_.overlay->toast(problem, Overlay::Tone::warning);
        return;
    }
    if (e.kind != Entry::Kind::clip) {
        put(e, Where::best);
        return;
    }
    if (const auto id = ClipId::parse(e.id)) showInSong(*id);
}

void Actions::useInstrument(const Entry& e) {
    const auto choice = shelves_.instrument(e);
    if (!choice.loadable()) {
        if (ui_.overlay) ui_.overlay->toast(choice.hint, Overlay::Tone::info);
        return;
    }
    const auto* facts = shelves_.samples.facts(e.id);
    if (!facts) return;
    const bool replace = choice.state == InstrumentChoice::State::replace;
    Json args{{"file", e.id}, {"device", choice.target.str()}};
    if (fileOf(ui_, e).hasFileExtension("sf2")) {
        args.update({{"bank", facts->bank}, {"program", facts->program}});
        if (replace) args["replace_instrument"] = true;
    }
    auto load = safely([this, e, args, revision = ui_.doc().revision(), track = ui_.editor().track] {
        if (ui_.doc().revision() != revision || ui_.editor().track != track) {
            if (ui_.overlay) ui_.overlay->toast(ui_.tr("The target changed. Select the sound again.", "目标已变化，请重新选择音色。"));
            return;
        }
        CommandContext context{ui_.session, ui_.doc(), Actor::user()};
        ui_.session.commands().execute(context, "instrument_load", args, [this, e, alive = std::weak_ptr<int>(alive_)](CommandResult result) {
            if (alive.expired()) return;
            if (result) {
                shelves_.favourites.used(e);
                if (isPlaying && isPlaying(e) && listen) listen(e);
            } else {
                if (result.error().code == "not_found") shelves_.samples.refresh();
                if (ui_.overlay) ui_.overlay->toast(errorText(result.error(), ui_.chinese), Overlay::Tone::error);
            }
        });
    });
    if (!replace) return load();
    if (!ui_.overlay) return;
    ui_.overlay->showDialog(ui_.tr("Switch to SoundFont?", "切换到 SoundFont？"),
        ui_.tr("This replaces the track’s instrument and its automation. Undo restores both.", "将替换此轨道的乐器及其自动化。可通过撤销一起恢复。"),
        {{ui_.tr("Cancel", "取消"), DialogButton::Role::cancel, {}}, {ui_.tr("Switch", "切换"), DialogButton::Role::primary, std::move(load)}});
}

void Actions::linkRack(const Entry& e, DeviceId device) {
    if (!ui_.overlay || !device) return;
    const auto file = fileOf(ui_, e);
    ui_.overlay->askText(ui_.tr("Load the NKI in Kontakt first, then name this rack", "请先在 Kontakt 中载入此 NKI，再为当前机架命名"),
        fromJuce(file.getFileNameWithoutExtension()), [this, e, device, revision = ui_.doc().revision(), alive = std::weak_ptr<int>(alive_)](std::string name) {
            if (alive.expired() || name.empty()) return;
            if (ui_.doc().revision() != revision || shelves_.instrument(e).target != device) {
                if (ui_.overlay) ui_.overlay->toast(ui_.tr("Kontakt changed. Try linking again.", "Kontakt 已变化，请重新关联。"));
                return;
            }
            if (!ui_.run("preset_save", {{"device", device.str()}, {"name", name}, {"instrument_file", e.id}})) return;
            shelves_.catalogue.refresh();
            if (ui_.overlay) ui_.overlay->toast(ui_.tr("Rack linked", "机架已关联"), Overlay::Tone::success);
        });
}

void Actions::showInSong(ClipId id) {
    const Track* owner = nullptr;
    if (ui_.project().findClip(id, &owner) == nullptr) return;
    auto& e = ui_.editor();
    e.track = owner->id;
    e.tracks.clear();
    e.clip = id;
    e.clips = {id};
    e.notify();
    if (const auto reveal = ui_.session.ui.reveal) reveal(owner->id, id, {});
}

// A new track on which the keys play this sample.
void Actions::playWithSampler(const Entry& e) {
    const juce::File file = fileOf(ui_, e);
    if (file == juce::File()) return;
    struct Arrived { std::optional<Result<Media>> media; };
    const auto arrived = std::make_shared<Arrived>();
    UiContext* ui = &ui_;
    const auto known = e.kind == Entry::Kind::media ? MediaId::parse(e.id) : std::nullopt;
    ui_.inBackground([pool = &ui_.engine().media(), arrived, file, known] {
        if (!known) arrived->media.emplace(pool->import(file));
    }, [ui, arrived, known, name = fromJuce(file.getFileNameWithoutExtension())] {
        MediaId sample = known.value_or(MediaId{});
        if (arrived->media && !*arrived->media) {
            if (ui->overlay != nullptr) ui->overlay->toast(errorText(arrived->media->error(), ui->chinese), Overlay::Tone::error);
            return;
        }
        const std::string label = ui->tr("Play with the sampler", "用采样器弹奏");
        ui->doc().beginGroup(EditInfo(label));
        if (arrived->media) ui->edit(label, {}, [&](Project& p) {
            Media m = std::move(arrived->media->value());
            m.id = sample = p.makeId<MediaId>();
            p.media.push_back(std::move(m));
        });
        const auto added = ui->ask("track_add", {{"type", "instrument"}, {"name", name}});
        const auto track = added ? TrackId::parse(added->data.value("track", std::string())) : std::nullopt;
        if (track && ui->run("device_add", {{"track", track->str()}, {"device", "sampler"}, {"name", name}, {"state", {{"sample", sample.str()}}}})) {
            ui->doc().endGroup();
            selectTrack(*ui, *track);
        } else {
            ui->doc().cancelGroup();
        }
    });
    shelves_.favourites.used(e);
}

// ---------------------------------------------------------------------------------------- removing
bool Actions::canRemove(const Entry& e) const {
    switch (e.kind) {
        case Entry::Kind::folder: {
            const auto roots = shelves_.samples.roots();
            return std::find(roots.begin(), roots.end(), fileOf(ui_, e)) != roots.end();
        }
        case Entry::Kind::preset: return shelves_.catalogue.isUserPreset(e);
        case Entry::Kind::media: {
            const auto id = MediaId::parse(e.id);
            const auto rest = shelves_.song.unused();
            return id && std::find(rest.begin(), rest.end(), *id) != rest.end();
        }
        default: return false;
    }
}

std::string Actions::removeText(const Entry& e) const {
    if (e.kind == Entry::Kind::folder) return ui_.tr("Remove from the library", "从库中移除");
    if (e.kind == Entry::Kind::media) return ui_.tr("Remove from the song", "从工程移除");
    return ui_.tr("Delete preset...", "删除音色…");
}

void Actions::remove(const std::vector<Entry>& entries) {
    std::vector<MediaId> media;
    for (const auto& e : entries) {
        if (!canRemove(e)) continue;
        if (e.kind == Entry::Kind::folder) ui_.run("library_folder_remove", {{"folder", e.id}});         // the files stay
        else if (e.kind == Entry::Kind::media) media.push_back(*MediaId::parse(e.id));
        else if (ui_.overlay != nullptr) {
            const auto* plugin = shelves_.catalogue.pluginOf(e);
            const Json params = {{"device", plugin != nullptr ? plugin->ref.name : e.id}, {"name", e.preset}};
            std::vector<DialogButton> buttons;
            buttons.push_back({ui_.tr("Cancel", "取消"), DialogButton::Role::cancel, {}});
            buttons.push_back({ui_.tr("Delete", "删除"), DialogButton::Role::danger, safely([this, params] {
                if (ui_.run("preset_remove", params)) shelves_.catalogue.refresh();
            })});
            ui_.overlay->showDialog(ui_.tr("Delete the preset \"", "删除音色“") + e.preset + ui_.tr("\"?", "”？"), ui_.tr("This cannot be undone. Songs that use it keep their sound.", "这一步无法撤销。已经用它的歌曲不受影响。"), std::move(buttons));
        }
    }
    if (!media.empty()) removeMedia(media);
}

void Actions::removeUnused() { removeMedia(shelves_.song.unused()); }

void Actions::removeMedia(const std::vector<MediaId>& media) {
    if (media.empty()) return;
    const auto n = media.size();
    ui_.edit(ui_.tr("Remove unused audio", "移除未使用的音频"), {}, [&](Project& p) {
        p.media.erase(std::remove_if(p.media.begin(), p.media.end(), [&](const Media& m) { return std::find(media.begin(), media.end(), m.id) != media.end(); }), p.media.end());
    });
    if (ui_.overlay == nullptr || ui_.doc().historyPosition() == 0) return;
    // Takes back this step and no other, whatever has happened since.
    const auto step = ui_.doc().history()[ui_.doc().historyPosition() - 1].id;
    ui_.overlay->toast(std::to_string(n) + ui_.tr(n == 1 ? " audio file removed from the song" : " audio files removed from the song", " 个音频已从工程移除"), Overlay::Tone::success, ui_.tr("Undo", "撤销"), safely([this, step] {
        const auto& history = ui_.doc().history();
        const auto at = ui_.doc().historyPosition();
        if (at > 0 && history[at - 1].id == step) ui_.run("edit_undo");
        else ui_.run("history", {{"action", "revert"}, {"id", "h" + std::to_string(step)}});
    }));
}

void Actions::copy(const std::vector<Entry>& entries) {
    std::string text;
    for (const auto& e : entries) {
        const auto row = shelves_.rowOf(e);
        const std::string line = e.kind == Entry::Kind::file || e.kind == Entry::Kind::folder ? e.id : row ? row->text : std::string();
        if (!line.empty()) text += (text.empty() ? "" : "\n") + line;
    }
    if (!text.empty() && clipboard().write) clipboard().write(text);
}

void Actions::rename(const Entry& e) {
    if (e.kind != Entry::Kind::clip) return;
    if (const auto id = ClipId::parse(e.id)) renameClip(ui_, *id);
}

void Actions::rescanPlugins() { ui_.run("plugin_scan", {{"all", true}}); }

// -------------------------------------------------------------------------------------------- menu
std::vector<MenuItem> Actions::menu(const std::vector<Entry>& entries) {
    std::vector<MenuItem> items;
    if (entries.empty()) {
        items.push_back(item(ui_.tr("Add sample folder...", "添加采样文件夹…"), "folder-plus", safely([this] { if (addFolder) addFolder(); })));
        items.push_back(item(ui_.tr("Read folders again", "重新读取文件夹"), "arrow-clockwise", safely([this] { shelves_.samples.refresh(); })));
        items.push_back(item(ui_.tr("Look for plug-ins", "扫描插件"), "plugs", safely([this] { ui_.run("plugin_scan"); })));
        items.push_back(shortcutItem(ui_, "view.search_browser", "magnifying-glass"));
        return items;
    }
    const Entry e = entries.front();
    const bool several = entries.size() > 1;
    if (!several && Shelves::canListen(e.kind) && listen && shelves_.presetProblem(e).empty() && (!e.instrumentFile() || shelves_.describe(e).canPlay)) {
        const bool playing = isPlaying && isPlaying(e);
        items.push_back(item(playing ? ui_.tr("Stop", "停止试听") : ui_.tr("Listen", "试听"), playing ? "stop.fill" : "play.fill", safely([this, e] { listen(e); })));
        items.push_back(MenuItem::line());
    }
    if (e.kind == Entry::Kind::clip) {
        addClip(e, items);
    } else {
        addPlacing(e, entries, items);
        if (!items.empty() && !items.back().separator) items.push_back(MenuItem::line());
        addKeeping(e, entries, items);
    }
    if (!items.empty() && items.back().separator) items.pop_back();
    return items;
}

void Actions::addClip(const Entry& e, std::vector<MenuItem>& items) {
    const auto id = ClipId::parse(e.id);
    if (!id || ui_.project().findClip(*id) == nullptr) return;
    items.push_back(item(ui_.tr("Show in the arrangement", "在编曲区定位"), "arrow-square-out", safely([this, id] { showInSong(*id); })));
    items.push_back(commandItem(ui_, "clip_duplicate", {{"clip", e.id}, {"to", barBeat(ui_.project(), playhead())}}, "arrow-line-down", ui_.tr("Put a copy at the playhead", "复制一份到播放头")));
    items.push_back(MenuItem::line());
    auto rest = clipMenu(ui_, *id);
    items.insert(items.end(), std::make_move_iterator(rest.begin()), std::make_move_iterator(rest.end()));
}

void Actions::addPlacing(const Entry& e, const std::vector<Entry>& entries, std::vector<MenuItem>& items) {
    if (e.instrumentFile() && entries.size() == 1) {
        const auto choice = shelves_.instrument(e);
        if (choice.state == InstrumentChoice::State::needsLink) {
            if (choice.target) items.push_back(item(ui_.tr("Open Kontakt", "打开 Kontakt"), "arrow-square-out",
                safely([this, id = choice.target] { if (ui_.window.onPluginWindow) ui_.window.onPluginWindow(id); })));
            items.push_back(item(ui_.tr("Link current Kontakt rack…", "关联当前 Kontakt 机架…"), "link-simple", safely([this, e, id = choice.target] { linkRack(e, id); })));
            items.back().enabled = static_cast<bool>(choice.target);
        } else {
            items.push_back(item(choice.loadable() ? ui_.tr("Load on the selected track", "载入选中轨道") : choice.status,
                                 "piano-keys", safely([this, e] { useInstrument(e); })));
            items.back().enabled = choice.loadable();
        }
        items.push_back(item(ui_.tr("Read folders again", "重新读取文件夹"), "arrow-clockwise", safely([this] { shelves_.samples.refresh(); })));
        return;
    }
    const auto dragged = drag(entries);
    if (!dragged) return;
    const DragContent content = contentOf(*dragged);
    const auto add = [&](const char* en, const char* zh, const char* icon, Where where, bool possible = true) {
        items.push_back(item(ui_.tr(en, zh), icon, safely([this, entries, where] { putAll(entries, where); })));
        items.back().enabled = possible;
    };
    const bool here = canDropOnTrack(ui_, *dragged, ui_.editor().track);
    switch (content) {
        case DragContent::audio:
        case DragContent::midi:
            add("Put at the playhead", "放到播放头", "arrow-line-down", Where::best);
            if (entries.size() > 1) add("Put on new tracks", "放到新轨道（每个一条）", "plus", Where::newTrack);
            else add("Put on a new track", "放到新轨道", "plus", Where::newTrack);
            if (entries.size() == 1 && content == DragContent::audio) items.push_back(item(ui_.tr("Play with the sampler", "用采样器弹奏"), "piano-keys", safely([this, e] { playWithSampler(e); })));
            break;
        case DragContent::instrument:
            add("Use on the selected track", "用在选中的轨道", "arrow-line-down", Where::best, here);
            add("Add on a new track", "添加到新轨道", "plus", Where::newTrack);
            break;
        case DragContent::audioEffect:
            add("Add to the selected track", "加到选中的轨道", "arrow-line-down", Where::best, here);
            add("Add to the master", "加到主输出", "speaker-high", Where::master);
            add("Add as a return track", "新建返回轨", "arrow-elbow-down-right", Where::newTrack);
            break;
        case DragContent::noteEffect: add("Add to the selected track", "加到选中的轨道", "arrow-line-down", Where::best, here); break;
        default: break;
    }
}

void Actions::addKeeping(const Entry& e, const std::vector<Entry>& entries, std::vector<MenuItem>& items) {
    const bool several = entries.size() > 1;
    if (Favourites::canHold(e.kind)) {
        const bool on = shelves_.favourites.contains(e.key());
        items.push_back(item(on ? ui_.tr("Remove from favourites", "取消收藏") : ui_.tr("Add to favourites", "收藏"), on ? "star.fill" : "star", safely([this, entries, on] {
            for (const auto& one : entries) shelves_.favourites.set(one, !on);
        })));
    }
    if (const auto file = fileOf(ui_, e); !several && file != juce::File()) items.push_back(item(showInFolderText(ui_), "folder-open", [file] { file.revealToUser(); }));
    if (e.kind == Entry::Kind::file || e.kind == Entry::Kind::folder) items.push_back(item(ui_.tr("Copy path", "复制路径"), "copy", safely([this, entries] { copy(entries); })));
    if (e.kind == Entry::Kind::folder) items.push_back(item(ui_.tr("Read again", "重新读取"), "arrow-clockwise", safely([this] { shelves_.samples.refresh(); })));
    if (e.kind == Entry::Kind::plugin || e.kind == Entry::Kind::failed) items.push_back(item(ui_.tr("Scan all plug-ins again", "重新扫描全部插件"), "arrow-clockwise", safely([this] { rescanPlugins(); })));

    if (ui_.askAi && !several && (isSound(e.kind) || e.kind == Entry::Kind::file)) {
        const auto row = shelves_.rowOf(e);
        items.push_back(MenuItem::line());
        items.push_back(item(ui_.tr("Ask AI for something similar...", "让 AI 找类似的…"), "sparkle", safely([this, name = row ? row->text : e.id] {
            if (ui_.askAi) ui_.askAi({}, ui_.tr("Find a few sounds similar to \"", "帮我找几个和“") + name + ui_.tr("\"", "”类似的声音"));
        })));
    }
    if (std::any_of(entries.begin(), entries.end(), [this](const Entry& one) { return canRemove(one); })) {
        items.push_back(MenuItem::line());
        MenuItem gone = item(removeText(e), "trash", safely([this, entries] { remove(entries); }));
        gone.danger = true;
        gone.shortcut = shortcuts(ui_).text("edit.delete");
        items.push_back(std::move(gone));
    }
}

}  // namespace bitlody::ui::browser
