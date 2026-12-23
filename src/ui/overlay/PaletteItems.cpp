#include "ui/overlay/PaletteItems.h"

#include "ui/overlay/Shortcuts.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <iterator>
#include <set>
#include <utility>

namespace bitlody::ui {

namespace {

// ----------------------------------------------------------------------------- words about commands
// Patterns fit a command name from its start, from its end ("*_remove"), or as a whole. The first one counts.
struct CommandIcon { std::string_view pattern, icon; };
constexpr CommandIcon kIcons[] = {
    {"transport_record", "record.fill"}, {"transport_stop", "stop.fill"}, {"transport_seek", "arrow-line-down"}, {"transport_", "play.fill"}, {"loop_", "repeat"}, {"metronome_", "metronome"}, {"panic", "speaker-x"},
    {"tempo_", "timer"}, {"meter_", "clock"}, {"key_", "music-note"}, {"swing_", "waves"}, {"marker_", "flag"}, {"time_", "arrows-out-line-horizontal"},
    {"edit_undo", "arrow-counter-clockwise"}, {"edit_redo", "arrow-clockwise"}, {"track_mute", "speaker-slash"}, {"track_unmute_all", "speaker-high"}, {"track_solo", "headphones"}, {"track_unsolo_all", "headphones"}, {"track_arm", "record.fill"},
    {"*_remove", "trash"}, {"*_delete", "trash"}, {"*_clear", "eraser"}, {"*_duplicate", "copy"}, {"*_split", "scissors"}, {"*_join", "arrows-merge"}, {"*_quantize", "magnet-straight"},
    {"song_save", "floppy-disk"}, {"song_open", "folder-open"}, {"song_new", "file-plus"}, {"song_export", "export"}, {"song_", "vinyl-record"}, {"track_add", "plus"}, {"track_", "rows"}, {"send_", "share-network"},
    {"clip_", "stack"}, {"note", "music-notes"}, {"chord", "piano-keys"}, {"device_", "sliders-horizontal"}, {"preset_", "swatches"}, {"automation_", "bezier-curve"}, {"plugin_", "plug"}, {"midi_", "keyboard"}, {"audio_", "speaker-high"},
    {"media_", "waveform"}, {"library_", "folder"}, {"analy", "chart-line"}, {"proposal_accept", "check"}, {"proposal_reject", "x"}, {"proposal", "sparkle"}, {"ui_", "layout"}, {"app_quit", "power"}, {"history", "clock-counter-clockwise"},
};

struct CommandTopic { std::string_view prefix; const char *en, *zh; };
constexpr CommandTopic kTopics[] = {
    {"transport_", "Transport", "走带"}, {"loop_", "Transport", "走带"}, {"metronome_", "Transport", "走带"}, {"panic", "Transport", "走带"},
    {"track_", "Tracks", "轨道"}, {"send_", "Tracks", "轨道"}, {"clip_", "Clips", "片段"}, {"note", "Notes", "音符"}, {"chord", "Notes", "音符"}, {"device_", "Devices", "设备"}, {"preset_", "Devices", "设备"},
    {"automation_", "Automation", "自动化"}, {"plugin_", "Plug-ins", "插件"}, {"edit_", "Editing", "编辑"}, {"history", "Editing", "编辑"}, {"proposal", "AI", "AI"},
    {"song_", "Song", "歌曲"}, {"tempo_", "Song", "歌曲"}, {"meter_", "Song", "歌曲"}, {"key_", "Song", "歌曲"}, {"swing_", "Song", "歌曲"}, {"marker_", "Song", "歌曲"}, {"time_", "Song", "歌曲"},
};

// What people may call it who learned it elsewhere.
struct CommandWords { std::string_view command; const char* words; };
constexpr CommandWords kMoreWords[] = {
    {"tempo_set", "bpm speed 速度 节奏 拍速"}, {"meter_set", "time signature 节拍 拍子"}, {"key_set", "scale tonality 音阶 调式"}, {"swing_set", "groove shuffle 律动"}, {"transport_seek", "jump goto bar locate 小节 定位"},
    {"panic", "midi reset hanging notes 静音 卡音"}, {"metronome_toggle", "click 打拍子 节拍器"}, {"marker_add", "section cue 段落"}, {"loop_toggle", "cycle repeat 循环 重复"}, {"loop_set", "cycle 循环"},
    {"track_add", "new channel 新建 新轨道"}, {"track_remove", "delete 移除"}, {"track_group", "folder bus 文件夹 总线"}, {"track_arm", "rec ready 录音准备"}, {"clip_split", "cut slice 剪开 分割"}, {"clip_join", "glue merge consolidate 粘合"},
    {"clip_duplicate", "copy repeat 复制"}, {"device_add", "effect plugin insert 效果器"}, {"song_save", "store 存档"}, {"song_new", "project 工程 项目"}, {"song_open", "load project 工程 项目"}, {"song_export", "render bounce mixdown wav mp3 flac 渲染 混缩"},
    {"song_info", "title artist author notes 标题 作者 备注"}, {"track_duplicate", "copy clone 克隆"}, {"app_quit", "exit close 关闭"},
};

// Worth offering although they cannot run without an answer.
constexpr std::string_view kAsking[] = {"tempo_set", "transport_seek", "meter_set", "key_set", "swing_set", "song_info", "preset_save"};

// Names of parameters, and of the values that some of them can have.
struct ParamWord { std::string_view name; const char *en, *zh; };
constexpr ParamWord kParamWords[] = {
    {"name", "Name", "名称"}, {"type", "Type", "类型"}, {"sound", "Sound", "音色"}, {"volume", "Volume", "音量"}, {"pan", "Pan", "声像"}, {"mute", "Mute", "静音"}, {"solo", "Solo", "独奏"}, {"color", "Colour", "颜色"}, {"group", "Group", "编组"},
    {"before", "In front of", "放在它前面"}, {"track", "Track", "轨道"}, {"clip", "Clip", "片段"}, {"device", "Device", "设备"}, {"at", "Position", "位置"}, {"to", "Where to", "目标"}, {"bpm", "Tempo", "速度"}, {"ramp", "Glide", "渐变"},
    {"meter", "Time signature", "拍号"}, {"key", "Key", "调性"}, {"amount", "Amount", "幅度"}, {"bars", "Bars", "小节"}, {"start", "Start", "起点"}, {"end", "End", "终点"}, {"length", "Length", "长度"}, {"times", "Times", "次数"}, {"on", "On", "打开"},
    {"by", "By how much", "移动多少"}, {"level", "Level", "电平"}, {"count_in", "Count-in bars", "预备小节"}, {"exclusive", "Only this one", "只留这一个"}, {"preset", "Preset", "预设"}, {"category", "Category", "分类"}, {"replace", "Replace", "覆盖同名"},
    {"text", "Text", "文字"}, {"keep_members", "Keep the tracks", "保留组内轨道"}, {"author", "Author", "作者"}, {"notes", "Notes", "备注"}, {"add_note", "Add a note", "加一条备注"}, {"value", "Value", "数值"}, {"grid", "Grid", "网格"}, {"strength", "Strength", "强度"},
    {"file", "File", "文件"}, {"format", "Format", "格式"}, {"linked", "Linked", "链接"}, {"gain", "Gain", "增益"}, {"pitch", "Pitch", "音高"}, {"query", "Search", "搜索"}, {"folder", "Folder", "文件夹"},
    {"instrument", "Instrument", "乐器"}, {"audio", "Audio", "音频"}, {"return", "Return", "返回"}, {"off", "Off", "关"}, {"stretch", "Keep the pitch", "保持音高"}, {"repitch", "Repitch", "随速度变调"}, {"all", "All", "全部"}, {"none", "None", "无"},
};

struct ParamHint { std::string_view command, param; const char *en, *zh; };
constexpr ParamHint kParamHints[] = {
    {"tempo_set", "bpm", "Beats per minute, e.g. 128", "每分钟拍数，例如 128"},
    {"transport_seek", "to", "Bar or bar:beat, e.g. 9 or 9:3", "小节，或 小节:拍，例如 9 或 9:3"},
    {"meter_set", "meter", "e.g. 3/4", "例如 3/4"},
    {"key_set", "key", "e.g. A minor, F# dorian", "例如 A minor、F# dorian"},
    {"swing_set", "amount", "0% is straight, about 60% a triplet feel", "0% 是平直，60% 左右接近三连音"},
    {"preset_save", "name", "Name of the preset", "预设的名称"},
};

// Only for AIs, or decided in a dialog.
constexpr std::string_view kNeverAsked[] = {"confirm", "discard", "track", "clip", "device", "section"};

bool startsWith(std::string_view text, std::string_view start) { return text.substr(0, start.size()) == start; }

bool fits(std::string_view pattern, std::string_view name) {
    if (pattern.front() == '*') {
        pattern.remove_prefix(1);
        return name.size() >= pattern.size() && name.substr(name.size() - pattern.size()) == pattern;
    }
    return startsWith(name, pattern);
}

template <class List>
bool isIn(const List& list, std::string_view name) { return std::find(std::begin(list), std::end(list), name) != std::end(list); }

std::string iconFor(std::string_view command) {
    const auto it = std::find_if(std::begin(kIcons), std::end(kIcons), [&](const CommandIcon& i) { return fits(i.pattern, command); });
    return it == std::end(kIcons) ? "command" : std::string(it->icon);
}

Caption topicOf(std::string_view command) {
    const auto it = std::find_if(std::begin(kTopics), std::end(kTopics), [&](const CommandTopic& t) { return startsWith(command, t.prefix); });
    return it == std::end(kTopics) ? Caption("Program", "程序") : Caption(it->en, it->zh);
}

Caption nameOfParam(const std::string& name) {
    for (const auto& w : kParamWords)
        if (w.name == name) return {w.en, w.zh};
    std::string readable = name;        // "pre_fader" -> "Pre fader"
    std::replace(readable.begin(), readable.end(), '_', ' ');
    if (!readable.empty()) readable[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(readable[0])));
    return readable;
}

std::string joined(const std::string& a, const std::string& b) { return a.empty() ? b : b.empty() ? a : a + " · " + b; }
Caption joined(const Caption& a, const Caption& b) { return {joined(a.en, b.en), joined(a.zh.empty() ? a.en : a.zh, b.zh.empty() ? b.en : b.zh)}; }

// -------------------------------------------------------------------------------------- the sources
void addCommands(UiContext& ui, std::vector<PaletteItem>& out) {
    const Shortcuts& keys = shortcuts(ui);
    std::set<std::string_view> offered;
    for (const auto& c : ui.session.commands().all()) {
        const bool asks = isIn(kAsking, c->name);
        if (!c->palette && !asks) continue;
        offered.insert(c->name);
        PaletteItem item;
        item.id = "command:" + c->name;
        item.title = {c->title, c->titleZh};
        item.note = topicOf(c->name);
        for (const auto& w : kMoreWords)
            if (w.command == c->name) item.words = w.words;
        item.icon = iconFor(c->name);
        item.shortcut = keys.textForCommand(c->name);
        item.browsable = true;
        item.weight = 0.35f;
        item.params = c->params;
        item.asksFirst = asks;
        item.run = [&ui, name = c->name](const Json& values) { return ui.run(name, values); };
        out.push_back(std::move(item));
    }
    // Shortcuts that do something no command in this list does: a command with certain parameters, or something that a
    // view does itself.
    for (const auto& s : keys.all()) {
        if (s.id == "palette.open" || (!s.command.empty() && s.params.empty() && offered.count(s.command) != 0) || !canRunShortcut(ui, s.id)) continue;
        PaletteItem item;
        item.id = "action:" + s.id;
        item.title = {s.title, s.titleZh};
        item.note = {nameOf(s.group, false), nameOf(s.group, true)};
        item.icon = s.command.empty() ? "command" : iconFor(s.command);
        item.shortcut = keys.text(s.id);
        item.browsable = true;
        item.weight = 0.25f;
        item.run = [&ui, id = s.id](const Json&) { return runShortcut(ui, id); };
        out.push_back(std::move(item));
    }
}

void addTracks(UiContext& ui, std::vector<PaletteItem>& out) {
    int number = 0;
    for (const auto& t : ui.project().tracks) {
        ++number;
        PaletteItem item;                   // without an id: in the next song it would be another track
        item.title = t->name;
        const std::string type = toString(t->type);
        item.note = joined(Caption("Track " + std::to_string(number), "轨道 " + std::to_string(number)), nameOfParam(type));
        item.icon = t->type == TrackType::audio ? "waveform" : t->type == TrackType::group ? "folder-simple" : t->type == TrackType::instrument ? "music-notes" : "share-network";
        item.color = ui.theme->track(t->color).base;
        item.weight = 0.8f;
        item.run = [&ui, id = t->id](const Json&) {
            if (ui.project().findTrack(id) == nullptr) return false;
            ui.editor().track = id;
            ui.editor().notify();
            if (ui.session.ui.reveal) ui.session.ui.reveal(id, {}, {});
            return true;
        };
        out.push_back(std::move(item));
    }
}

// Something that makes or changes sound. `sound`: the name by which the commands know it.
PaletteItem soundItem(UiContext& ui, DeviceKind kind, const std::string& sound) {
    PaletteItem item;
    item.id = "sound:" + sound;
    const bool instrument = kind == DeviceKind::instrument;
    item.words = instrument ? "instrument new track 乐器 新轨道 音色" : kind == DeviceKind::noteEffect ? "note effect 音符效果 效果器" : "effect 效果器";
    item.run = [&ui, instrument, sound](const Json&) { return instrument ? ui.run("track_add", {{"sound", sound}}) : ui.run("device_add", {{"device", sound}}); };
    return item;
}

void addDevices(UiContext& ui, std::vector<PaletteItem>& out) {
    const auto& commands = ui.session.commands();
    const bool tracks = commands.find("track_add") != nullptr, devices = commands.find("device_add") != nullptr;
    const auto usable = [&](DeviceKind kind) { return kind == DeviceKind::instrument ? tracks : devices; };
    const auto iconOf = [&](const DeviceSpec& spec) { return ui.gfx.icons.has(spec.icon) ? spec.icon : std::string(spec.kind == DeviceKind::instrument ? "piano-keys" : "sliders-horizontal"); };

    for (const auto& spec : builtinDevices()) {
        if (!usable(spec.kind)) continue;
        PaletteItem item = soundItem(ui, spec.kind, spec.type);
        item.title = {spec.name, spec.nameZh};
        item.note = joined(spec.kind == DeviceKind::instrument ? Caption("New track", "新轨道") : Caption("Add effect", "添加效果"), Caption(spec.category, spec.categoryZh));
        item.icon = iconOf(spec);
        item.weight = 0.3f;
        out.push_back(std::move(item));
    }
    const Command* const list = commands.find("preset_list");
    for (const auto& spec : builtinDevices()) {
        if (!usable(spec.kind)) continue;
        const Caption device(spec.name, spec.nameZh);
        const auto add = [&](const Caption& title, const std::string& name, const Caption& category) {
            PaletteItem item = soundItem(ui, spec.kind, spec.type + ": " + name);
            item.title = title;
            item.note = joined(device, category);
            item.words += " preset 预设";
            item.icon = iconOf(spec);
            out.push_back(std::move(item));
        };
        for (const auto& p : spec.presets) add({p.name, p.nameZh}, p.name, {p.category, p.categoryZh});
        if (list == nullptr) continue;
        // Those that the user has saved. Asked for quietly: that there are none is no error for a person.
        CommandContext context{ui.session, ui.doc(), Actor::user()};
        const auto answer = commands.executeNow(context, list->name, {{"device", spec.type}});
        const auto found = answer ? answer->data.find("presets") : Json::const_iterator();
        if (!answer || found == answer->data.end() || !found->is_array()) continue;
        for (const auto& p : *found)
            if (p.is_object() && p.value("user", false)) add(p.value("name", std::string()), p.value("name", std::string()), Caption("Yours", "我的"));
    }
    for (const auto& plugin : ui.engine().plugins().plugins()) {
        const DeviceKind kind = plugin.isInstrument ? DeviceKind::instrument : plugin.isNoteEffect ? DeviceKind::noteEffect : DeviceKind::audioEffect;
        if (!usable(kind)) continue;
        PaletteItem item = soundItem(ui, kind, plugin.ref.identifier);
        item.title = plugin.ref.name;
        item.note = joined(Caption(plugin.ref.format), Caption(plugin.ref.vendor));
        item.words += " plugin plug-in 插件";
        item.icon = "plug";
        item.weight = plugin.favourite ? 0.6f : 0.2f;
        out.push_back(std::move(item));
    }
}

void addSettings(UiContext& ui, std::vector<PaletteItem>& out) {
    // The window follows the settings. Without a window (tests, screenshots) the context has to be changed here.
    const auto add = [&](const std::string& key, const Json& value, Caption title, const char* words, const char* icon, bool on, std::function<void()> apply) {
        PaletteItem item;
        item.id = "setting:" + key + "=" + (value.is_string() ? value.get<std::string>() : value.dump());
        item.title = std::move(title);
        item.note = {"Setting", "设置"};
        item.words = words;
        item.icon = icon;
        item.on = on;
        item.weight = 0.1f;
        item.run = [&ui, key, value, apply = std::move(apply)](const Json&) {
            if (apply) apply();
            ui.session.settings().set(key, value);
            ui.requestFrame();
            return true;
        };
        out.push_back(std::move(item));
    };
    const auto& settings = ui.session.settings();
    for (const auto& theme : allThemes())
        add("ui.theme", theme.id, {"Theme: " + theme.name, "主题：" + theme.nameZh}, "colour color appearance dark light 外观 颜色 配色 深色 浅色", "palette", ui.theme->id == theme.id, [&ui, id = theme.id] { ui.theme = &findTheme(id); });
    const auto language = [&](const char* id, const char* name, const char* words) {
        add("ui.language", id, {std::string("Language: ") + name, std::string("语言：") + name}, words, "translate", ui.language() == id, [&ui, id = std::string(id)] { ui.setLanguage(id); });
    };
    language("zh", "简体中文", "chinese simplified 简体 汉语 中文");
    language("zh-Hant", "繁體中文", "chinese traditional taiwan 繁体 繁體 正體 台湾 中文");
    language("en", "English", "英文 英语");
    // Switches: choosing one again brings the other state back.
    const bool still = ui.reducedMotion, tips = settings.get("ui.tooltips", true);
    add("ui.reducedMotion", !still, {"Less motion", "减少动画"}, "animation reduced effects 动效", "wind", still, [&ui, still] { ui.reducedMotion = !still; });
    add("ui.tooltips", !tips, {"Tooltips", "工具提示"}, "help hints 气泡 帮助", "chat-text", tips, {});
    const float zoom = settings.get("ui.zoom", 1.0f);
    for (const int percent : {75, 100, 125, 150, 175, 200})
        add("ui.zoom", percent / 100.0, {"Interface size: " + std::to_string(percent) + "%", "界面大小：" + std::to_string(percent) + "%"}, "zoom scale 缩放", "magnifying-glass-plus", std::abs(zoom * 100.0f - static_cast<float>(percent)) < 0.5f, {});
}

}  // namespace

std::vector<PaletteItem> paletteItems(UiContext& ui) {
    std::vector<PaletteItem> out;
    addCommands(ui, out);
    addTracks(ui, out);
    addDevices(ui, out);
    addSettings(ui, out);
    return out;
}

// ------------------------------------------------------------------------------------------ search
PaletteSearch::PaletteSearch(std::vector<PaletteItem> items, std::vector<std::string> recent, bool chinese) : items_(std::move(items)), age_(items_.size(), -1), chinese_(chinese) {
    for (const auto& id : recent) {
        const auto it = std::find_if(items_.begin(), items_.end(), [&](const PaletteItem& i) { return !i.id.empty() && i.id == id; });
        if (it == items_.end()) continue;           // a track that was deleted, a plug-in that is gone
        const auto index = static_cast<std::size_t>(it - items_.begin());
        if (age_[index] >= 0) continue;
        age_[index] = static_cast<int>(recent_.size());
        recent_.push_back(index);
    }
}

void PaletteSearch::prepare() {
    if (!texts_.empty()) return;
    texts_.reserve(items_.size());
    for (const auto& i : items_) {
        const auto pick = [this](const Caption& c) -> const std::string& { return chinese_ && !c.zh.empty() ? c.zh : c.en; };
        const auto rest = [this](const Caption& c) -> const std::string& { return chinese_ ? c.en : c.zh; };
        texts_.push_back({SearchText(pick(i.title)), SearchText(i.title.zh.empty() ? std::string() : rest(i.title)), SearchText(i.note.en + " " + i.note.zh), SearchText(i.words)});
    }
}

// How well one term fits one item, best of all its texts.
float PaletteSearch::match(const Texts& t, std::u32string_view term, PaletteHit& hit) const {
    std::vector<bool> used;
    const float title = t.title.match(term, &used), other = t.other.match(term) * 0.95f;
    const float around = std::max(t.note.match(term) * 0.55f, t.words.match(term) * 0.6f);
    const float best = std::max({title, other, around});
    if (best <= 0.0f) return 0.0f;
    if (title >= other && title >= around) {
        hit.used.resize(used.size(), false);
        for (std::size_t i = 0; i < used.size(); ++i)
            if (used[i]) hit.used[i] = true;
    } else if (other >= around) {
        hit.byOtherName = true;
    }
    return best;
}

std::vector<PaletteHit> PaletteSearch::find(std::string_view typed) {
    constexpr std::size_t kMostHits = 60, kMostRecent = 6;
    std::vector<PaletteHit> hits;
    const auto terms = searchTerms(typed);
    if (terms.empty()) {
        const auto list = [&](std::size_t index, bool recent) {
            PaletteHit h;
            h.item = index;
            h.recent = recent;
            hits.push_back(std::move(h));
        };
        for (std::size_t i = 0; i < std::min(kMostRecent, recent_.size()); ++i) list(recent_[i], true);
        for (std::size_t i = 0; i < items_.size(); ++i)
            if (items_[i].browsable && (age_[i] < 0 || age_[i] >= static_cast<int>(kMostRecent))) list(i, false);
        return hits;
    }

    prepare();
    for (std::size_t i = 0; i < items_.size(); ++i) {
        PaletteHit h;
        h.item = i;
        std::size_t matched = 0;
        float sum = 0.0f;
        for (; matched < terms.size(); ++matched) {
            const float s = match(texts_[i], terms[matched], h);
            if (s <= 0.0f) break;
            sum += s;
        }
        if (matched == 0) continue;
        const PaletteItem& item = items_[i];
        if (matched < terms.size()) {
            // The rest may be the answer to what the item is going to ask: "tempo 128", "key A minor".
            if (!item.asksFirst) continue;
            h.answer = textAfterTerms(typed, matched);
        }
        h.score = sum / static_cast<float>(terms.size()) + item.weight;      // what fits completely comes before what takes the rest as an answer
        if (age_[i] >= 0) h.score += 1.2f / (1.0f + 0.25f * static_cast<float>(age_[i]));
        hits.push_back(std::move(h));
    }
    std::stable_sort(hits.begin(), hits.end(), [](const PaletteHit& a, const PaletteHit& b) { return a.score > b.score; });
    if (hits.size() > kMostHits) hits.resize(kMostHits);
    return hits;
}

// --------------------------------------------------------------------------------------- questions
namespace {

// The first example in a description that was written for AIs: "\"-12dB\", the default of a new send" -> "-12dB".
std::string exampleIn(const std::string& description) {
    const auto from = description.find('"');
    const auto to = from == std::string::npos ? from : description.find('"', from + 1);
    return to == std::string::npos ? std::string() : description.substr(from + 1, to - from - 1);
}

std::vector<PaletteQuestion::Choice> colours(const UiContext& ui) {
    static constexpr const char* names[16][2] = {{"Red", "红"}, {"Orange", "橙"}, {"Yellow", "黄"}, {"Lime", "黄绿"}, {"Green", "绿"}, {"Teal", "青绿"}, {"Cyan", "青"}, {"Blue", "蓝"},
                                                 {"Indigo", "靛"}, {"Violet", "紫"}, {"Magenta", "品红"}, {"Pink", "粉"}, {"Rose", "玫瑰"}, {"Brown", "棕"}, {"Grey", "灰"}, {"White", "白"}};
    std::vector<PaletteQuestion::Choice> out;
    for (int i = 0; i < 16; ++i) out.push_back({i, {names[i][0], names[i][1]}, ui.theme->track(i).base});
    return out;
}

}  // namespace

std::vector<PaletteQuestion> questionsFor(UiContext& ui, const PaletteItem& item) {
    const std::string_view command = startsWith(item.id, "command:") ? std::string_view(item.id).substr(8) : std::string_view();
    std::vector<PaletteQuestion> out;
    for (const auto& p : item.params) {
        const std::string type = p.schema.value("type", std::string());
        const std::string description = p.schema.value("description", std::string());
        if (type == "array" || type == "object" || p.schema.contains("anyOf") || (!p.required && isIn(kNeverAsked, p.name))) continue;
        PaletteQuestion q;
        q.param = p.name;
        q.title = nameOfParam(p.name);
        q.required = p.required;
        if (const auto values = p.schema.find("enum"); values != p.schema.end() && values->is_array()) {
            for (const auto& v : *values)
                if (v.is_string()) q.choices.push_back({v, nameOfParam(v.get<std::string>())});
        } else if (type == "boolean") {
            q.choices = {{true, {"Yes", "是"}}, {false, {"No", "否"}}};
        } else if (p.name == "color") {
            q.choices = colours(ui);
        } else if (p.name == "track" || p.name == "before") {
            for (const auto& t : ui.project().tracks) q.choices.push_back({t->id.str(), t->name, ui.theme->track(t->color).base});
            if (q.choices.empty()) continue;
        }
        const auto hint = std::find_if(std::begin(kParamHints), std::end(kParamHints), [&](const ParamHint& h) { return h.command == command && h.param == p.name; });
        if (hint != std::end(kParamHints)) {
            q.hint = {hint->en, hint->zh};
        } else if (q.choices.empty()) {
            const std::string example = exampleIn(description);
            q.hint = {description, example.empty() ? std::string() : "例如 " + example};
        }
        out.push_back(std::move(q));
    }
    std::stable_sort(out.begin(), out.end(), [](const PaletteQuestion& a, const PaletteQuestion& b) { return a.required && !b.required; });
    return out;
}

}  // namespace bitlody::ui
