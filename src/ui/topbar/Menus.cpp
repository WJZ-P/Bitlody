#include "ui/topbar/Menus.h"

#include "ui/controls/Scroll.h"
#include "ui/controls/TextField.h"
#include "ui/song/DevicePicker.h"
#include "ui/song/DragItems.h"
#include "ui/song/SongMenus.h"
#include "ui/topbar/History.h"
#include "ui/topbar/Text.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace bitlody::ui::topbar {

namespace fonts = gfx::fonts;

namespace {

// ------------------------------------------------------------------------------------ song info
struct Info { std::string name, author, notes; };

class SongInfoView final : public View {
public:
    SongInfoView(UiContext& context, std::shared_ptr<Info> info)
        : View(context), info_(std::move(info)), name_(context, {"Name of the song", "歌曲名称"}), author_(context, {"Who made it", "作者"}),
          notes_(context, {"Lyrics, ideas, and rules for everybody who works on this song, AIs included", "歌词、想法，以及给所有协作者（包括 AI）的约定"}) {
        id = "song_info";
        name_.id = "song_info.name";
        author_.id = "song_info.author";
        notes_.id = "song_info.notes";
        name_.setText(info_->name);
        author_.setText(info_->author);
        notes_.setText(info_->notes);
        name_.onChange = [this](const std::string& t) { info_->name = t; };
        author_.onChange = [this](const std::string& t) { info_->author = t; };
        notes_.onChange = [this](const std::string& t) { info_->notes = t; };
        for (View* v : {static_cast<View*>(&name_), static_cast<View*>(&author_), static_cast<View*>(&notes_)}) addAndMakeVisible(v);
        setSize(420, 236);
    }
    void resized() override {
        name_.setBounds(kLabel, 0, getWidth() - kLabel, 28);
        author_.setBounds(kLabel, 36, getWidth() - kLabel, 28);
        notes_.setBounds(kLabel, 72, getWidth() - kLabel, getHeight() - 72);
    }
    void draw(Canvas& c) override {
        const char* const names[] = {ui.tr("Name", "名称"), ui.tr("Author", "作者"), ui.tr("Notes", "备注")};
        for (int i = 0; i < 3; ++i) c.textIn(fonts::body, {0.0f, 36.0f * static_cast<float>(i), kLabel - 8.0f, 28.0f}, names[i], theme().textDim);
    }

private:
    static constexpr int kLabel = 64;
    std::shared_ptr<Info> info_;
    TextField name_, author_;
    TextArea notes_;
};

const char* const kPages[][3] = {{"audio", "Audio settings...", "音频设置…"}, {"midi", "MIDI settings...", "MIDI 设置…"}, {"plugins", "Plug-in settings...", "插件设置…"}};

}  // namespace

// ----------------------------------------------------------------------------------------- titles
MenuTitle::MenuTitle(UiContext& context, Caption text, std::function<std::vector<MenuItem>()> items) : Control(context), text_(std::move(text)), items_(std::move(items)) {}

float MenuTitle::textWidth() const { return ui.gfx.text.measure(fonts::body, text_.in(ui)); }

void MenuTitle::openMenu() {
    if (ui.overlay != nullptr) ui.overlay->showMenu(items_(), *this, area());
}

void MenuTitle::draw(Canvas& c) {
    const Theme& t = theme();
    const bool open = ui.overlay != nullptr && ui.overlay->isOpenFor(*this);
    const float h = open ? 1.0f : hover();
    if (h > 0.01f) c.box(area().inset(0.0f, 1.0f), (open ? t.raisedHover : t.raised).fade(h), t.controlRadius);
    drawFocus(c, area().inset(2.0f), 3.0f);
    c.textIn(fonts::body, area(), text_.in(ui), t.text, Align::center);
}

void MenuTitle::mouseDown(const juce::MouseEvent& e) {
    if (acceptPress(e)) openMenu();
}

bool MenuTitle::keyPressed(const juce::KeyPress& key) {
    if (!isActivation(key) && !key.isKeyCode(juce::KeyPress::downKey)) return Control::keyPressed(key);
    openMenu();
    return true;
}

// -------------------------------------------------------------------------------------------- bar
MenuBar::MenuBar(UiContext& context, SongState& state, ShortcutTarget& bar) : View(context), state_(state), bar_(bar) {
    id = "topbar.menus";
    const auto add = [this](const char* name, Caption text, std::vector<MenuItem> (MenuBar::*items)()) {
        auto title = std::make_unique<MenuTitle>(ui, std::move(text), [this, items] {
            state_.update();
            return (this->*items)();
        });
        title->id = name;
        addAndMakeVisible(*title);
        titles_.push_back(std::move(title));
    };
    add("menu.file", {"File", "文件"}, &MenuBar::fileItems);
    add("menu.edit", {"Edit", "编辑"}, &MenuBar::editItems);
    add("menu.add", {"Add", "添加"}, &MenuBar::addItems);
    add("menu.view", {"View", "视图"}, &MenuBar::viewItems);
    add("menu.tools", {"Tools", "工具"}, &MenuBar::toolItems);
    add("menu.help", {"Help", "帮助"}, &MenuBar::helpItems);
}

int MenuBar::widthWith(int gap) const {
    float width = 0.0f;
    for (const auto& t : titles_) width += std::ceil(t->textWidth()) + static_cast<float>(gap);
    return static_cast<int>(width);
}

void MenuBar::setGap(int gap) {
    if (std::exchange(gap_, gap) != gap) resized();
}

void MenuBar::resized() {
    int x = 0;
    for (const auto& t : titles_) {
        const int w = static_cast<int>(std::ceil(t->textWidth())) + gap_;
        t->setBounds(x, 0, w, getHeight());
        x += w;
    }
}

// Does what the shortcut does. The panel with the keyboard comes first, then the window, then this bar.
MenuItem MenuBar::key(const char* id, std::string icon, bool checked) {
    MenuItem m = shortcutItem(ui, id, std::move(icon));
    m.checked = checked;
    if (!m.enabled)
        if (auto action = bar_.actionFor(id)) {
            m.enabled = true;
            m.action = std::move(action);
        }
    return m;
}

MenuItem MenuBar::windowItem(const char* en, const char* zh, std::string icon, const std::function<void()>& action) {
    MenuItem m = item(ui.tr(en, zh), std::move(icon), action);
    m.enabled = action != nullptr;
    return m;
}

// ------------------------------------------------------------------------------------------- file
std::vector<MenuItem> MenuBar::fileItems() {
    std::vector<MenuItem> items{key("song.new", "file-plus"), key("song.open", "folder-open"), submenu(ui.tr("Open recent", "最近打开"), "clock-counter-clockwise", recentItems())};
    items.back().enabled = !items.back().submenu.empty();
    items.push_back(MenuItem::line());
    items.push_back(key("song.save", "floppy-disk"));
    items.push_back(key("song.save_as"));
    items.push_back(MenuItem::line());
    items.push_back(windowItem("Import audio or MIDI...", "导入音频或 MIDI…", "download-simple", ui.window.onImport));
    items.push_back(key("song.export", "export"));
    items.push_back(windowItem("Export MIDI...", "导出 MIDI…", "music-notes", onExportMidi));
    items.push_back(MenuItem::line());
    items.push_back(item(ui.tr("Song info and notes...", "歌曲信息和备注…"), "note-pencil", [this] { showSongInfo(); }));
    items.push_back(MenuItem::line());
    items.push_back(key("program.quit", "power"));
    return items;
}

std::vector<MenuItem> MenuBar::recentItems() {
    std::vector<MenuItem> items;
    for (const auto& file : ui.session.recentSongs()) {
        if (items.size() == 10) break;
        items.push_back(item(fromJuce(file.getFileNameWithoutExtension()), "music-notes", [this, file] { openRecent(file); }));
        items.back().shortcut = fromJuce(file.getParentDirectory().getFileName());          // tells two songs of the same name apart
        items.back().checked = file == ui.session.songFile();
    }
    return items;
}

void MenuBar::openRecent(const juce::File& file) {
    UiContext* const u = &ui;
    const Json params = {{"path", fromJuce(file.getFullPathName())}};
    if (!u->doc().isModified() || u->overlay == nullptr) {
        u->run("song_open", params);
        return;
    }
    const auto open = [u, params](bool discard) {
        Json p = params;
        if (discard) p["discard"] = true;
        u->run("song_open", p);
    };
    std::vector<DialogButton> buttons{{ui.tr("Cancel", "取消"), DialogButton::Role::cancel, {}}, {ui.tr("Don't save", "不保存"), DialogButton::Role::danger, [open] { open(true); }}};
    if (ui.session.songFile() != juce::File()) buttons.push_back({ui.tr("Save", "保存"), DialogButton::Role::primary, [u, open] { if (u->run("song_save")) open(false); }});
    ui.overlay->showDialog(ui.tr("Save the changes first?", "先保存修改吗？"), "\"" + ui.project().name + "\"" + ui.tr(" has changes that are not saved yet.", " 有还没保存的修改。"), std::move(buttons));
}

void MenuBar::showSongInfo() {
    if (ui.overlay == nullptr) return;
    const Project& p = ui.project();
    const Info before{p.name, p.author, p.notes};
    const auto info = std::make_shared<Info>(before);
    UiContext* const u = &ui;
    ui.overlay->showDialog(ui.tr("Song info", "歌曲信息"), std::make_unique<SongInfoView>(ui, info),
                           {{ui.tr("Cancel", "取消"), DialogButton::Role::cancel, {}}, {ui.tr("Done", "完成"), DialogButton::Role::primary, [u, info, before] {
                                 // Only what was changed here: an AI may have written the rest in the meantime.
                                 Json params = Json::object();
                                 if (info->name != before.name && !info->name.empty()) params["name"] = info->name;
                                 if (info->author != before.author) params["author"] = info->author;
                                 if (info->notes != before.notes) params["notes"] = info->notes;
                                 if (!params.empty()) u->run("song_info", params);
                             }}});
}

// ------------------------------------------------------------------------------------------- edit
std::vector<MenuItem> MenuBar::editItems() {
    const std::string undo = undoLabel(ui), redo = redoLabel(ui);
    std::vector<MenuItem> items{key("edit.undo", "arrow-counter-clockwise"), key("edit.redo", "arrow-clockwise")};
    items[0].enabled = !undo.empty();
    items[1].enabled = !redo.empty();
    if (!undo.empty()) items[0].text += ui.tr(": ", "：") + undo;
    if (!redo.empty()) items[1].text += ui.tr(": ", "：") + redo;
    items.push_back(windowItem("History...", "历史…", "clock-counter-clockwise", onHistory));
    items.push_back(MenuItem::line());
    items.push_back(key("edit.cut", "scissors"));
    items.push_back(key("edit.copy", "copy"));
    items.push_back(key("edit.paste", "clipboard"));
    items.push_back(key("edit.paste_in_place"));
    items.push_back(key("edit.duplicate", "stack-simple"));
    items.push_back(key("edit.duplicate_linked", "link-simple"));
    items.push_back(key("edit.delete", "trash"));
    items.push_back(MenuItem::line());
    items.push_back(key("edit.select_all", "selection-plus"));
    items.push_back(key("edit.select_none"));
    items.push_back(key("edit.rename", "pencil-simple"));
    items.push_back(MenuItem::line());
    items.push_back(key("edit.split", "knife"));
    items.push_back(key("edit.join", "arrows-merge"));
    items.push_back(key("edit.mute", "speaker-slash"));
    items.push_back(key("edit.quantize", "magnet-straight"));
    items.push_back(key("edit.quantize_options"));
    items.push_back(submenu(ui.tr("Move", "移动"), "arrows-left-right", {key("edit.nudge_left"), key("edit.nudge_right"), key("edit.nudge_left_fine"), key("edit.nudge_right_fine")}));
    items.push_back(MenuItem::line());
    items.push_back(submenu(ui.tr("Snap and grid", "吸附与网格"), "grid-four", gridItems()));
    return items;
}

std::vector<MenuItem> MenuBar::gridItems() {
    const auto& e = ui.editor();
    std::vector<MenuItem> items{key("grid.snap", {}, e.snap), key("grid.triplets", {}, e.triplets), MenuItem::line(), key("grid.adaptive", {}, e.grid == 0)};
    for (const GridKey& g : kGridKeys) items.push_back(key(g.id, {}, e.grid == kTicksPerBeat * 4 / g.division));
    return items;
}

// -------------------------------------------------------------------------------------------- add
std::vector<MenuItem> MenuBar::addItems() {
    UiContext* const u = &ui;
    std::vector<MenuItem> items = addTrackMenu(ui);
    for (std::size_t i = 1; i < items.size(); ++i) items[i].shortcut.clear();        // the key makes the first kind only
    const juce::Component::SafePointer<View> owner(titles_[2].get());
    items.push_back(MenuItem::line());
    items.push_back(item(ui.tr("Track with an instrument...", "选乐器新建轨道…"), "guitar", [u, owner] {
        if (owner == nullptr) return;
        showDevicePicker(*u, *owner, owner->area(), {DeviceKind::instrument}, [u](const PickedDevice& d) {
            u->run("track_add", {{"type", "instrument"}, {"sound", d.preset.empty() ? d.device : d.device + ": " + d.preset}, {"name", d.name}});
        });
    }));
    const Track* const selected = ui.project().findTrack(ui.editor().track);
    items.push_back(item(selected != nullptr ? ui.tr("Effect on ", "给轨道加效果：") + selected->name + "..." : ui.tr("Effect on the selected track...", "给选中的轨道加效果…"), "sliders-horizontal", [u, owner] {
        const Track* const track = u->project().findTrack(u->editor().track);
        if (owner == nullptr || track == nullptr) return;
        std::vector<DeviceKind> kinds{DeviceKind::audioEffect};
        if (track->type == TrackType::instrument) kinds.push_back(DeviceKind::noteEffect);
        showDevicePicker(*u, *owner, owner->area(), std::move(kinds), [u, id = track->id](const PickedDevice& d) { u->run("device_add", d.params(id)); });
    }));
    items.back().enabled = selected != nullptr;

    items.push_back(MenuItem::line());
    items.push_back(key("marker.add", "flag"));
    const Project& p = ui.project();
    const EditorState& e = ui.editor();
    const bool range = e.rangeEnd > e.rangeStart, loop = p.loop.enabled && p.loop.end > p.loop.start;
    const std::string bars = range ? barBeat(p, e.rangeStart) + "-" + barBeat(p, e.rangeEnd) : barBeat(p, p.loop.start) + "-" + barBeat(p, p.loop.end);
    items.push_back(item(range || !loop ? ui.tr("Section over the selected time", "把选中的时间设为段落") : ui.tr("Section over the loop", "把循环区设为段落"), "tag", [u, bars] { u->run("marker_add", {{"bars", bars}}); }));
    items.back().enabled = range || loop;
    const std::string here = barBeat(p, state_.playhead()), bar = std::to_string(state_.map().barIndexAt(state_.playhead()) + 1);
    items.push_back(item(ui.tr("Tempo change at the playhead", "在播放头添加速度变化"), "gauge", [u, here, bpm = state_.map().bpmAt(static_cast<double>(state_.playhead()))] { u->run("tempo_set", {{"bpm", bpm}, {"at", here}}); }));
    items.back().enabled = state_.playhead() != state_.tempo().pos;

    items.push_back(MenuItem::line());
    items.push_back(item(ui.tr("Insert an empty bar at the playhead", "在播放头插入一个空小节"), "arrows-out-line-horizontal", [u, bar] { u->run("time_insert", {{"at", bar}, {"length", "1 bar"}}); }));
    items.push_back(item(ui.tr("Repeat the selected time", "把选中的时间重复一遍"), "copy", [u, bars] { u->run("time_duplicate", {{"bars", bars}}); }));
    items.back().enabled = range;
    items.push_back(item(ui.tr("Delete the selected time", "删除选中的时间"), "trash", [u, bars] { u->run("time_delete", {{"bars", bars}}); }));
    items.back().enabled = range;
    items.back().danger = true;
    return items;
}

// ------------------------------------------------------------------------------------------- view
std::vector<MenuItem> MenuBar::viewItems() {
    const auto& e = ui.editor();
    const auto shows = [&](DockTab tab) { return e.dock == tab; };
    std::vector<MenuItem> items{
        key("view.arrangement", "rows"), key("view.piano_roll", "piano-roll", shows(DockTab::pianoRoll)), key("view.step_grid", "grid-nine", shows(DockTab::stepGrid)), key("view.mixer", "faders", shows(DockTab::mixer)),
        key("view.devices", "sliders-horizontal", shows(DockTab::devices)), key("view.audio_clip", "waveform", shows(DockTab::audioClip)), MenuItem::line(),
        key("view.browser", {}, e.browserOpen), key("view.dock", {}, e.dock != DockTab::none), key("view.ai_panel", {}, e.aiPanelOpen), key("transport.follow", {}, e.followPlayhead), MenuItem::line(),
        key("view.zoom_in", "magnifying-glass-plus"), key("view.zoom_out", "magnifying-glass-minus"), key("view.zoom_all", "arrows-out-line-horizontal"), key("view.zoom_selection"), MenuItem::line()};
    for (auto& more : appearanceItems()) items.push_back(std::move(more));
    items.push_back(key("view.fullscreen", "arrows-out-simple"));
    return items;
}

std::vector<MenuItem> MenuBar::appearanceItems() {
    UiContext* const u = &ui;
    std::vector<MenuItem> themes, languages;
    for (const auto& theme : allThemes()) {
        themes.push_back(item(ui.tr(theme.name, theme.nameZh), {}, [u, name = theme.id] {
            u->theme = &findTheme(name);
            u->session.settings().set("ui.theme", name);
            u->requestFrame();
        }));
        themes.back().checked = theme.id == ui.theme->id;
    }
    for (const bool chinese : {true, false}) {
        languages.push_back(item(chinese ? "中文" : "English", {}, [u, chinese] {
            u->chinese = chinese;
            u->session.settings().set("ui.language", chinese ? "zh" : "en");
            u->requestFrame();
        }));
        languages.back().checked = chinese == ui.chinese;
    }
    return {submenu(ui.tr("Interface size", "界面大小"), "monitor", {key("ui.zoom_in"), key("ui.zoom_out"), key("ui.zoom_auto")}), submenu(ui.tr("Theme", "主题"), "palette", std::move(themes)),
            submenu(ui.tr("Language", "语言"), "translate", std::move(languages))};
}

// ------------------------------------------------------------------------------------------ tools
std::vector<MenuItem> MenuBar::toolItems() {
    UiContext* const u = &ui;
    std::vector<MenuItem> items{key("palette.open", "command"), key("ai.ask", "sparkle")};
    if (!items.back().enabled && ui.askAi) {
        items.back().enabled = true;
        items.back().action = [u] { if (u->askAi) u->askAi({}, {}); };
    }
    if (ui.session.proposals().pending() != nullptr) {
        items.push_back(key("ai.accept", "check"));
        items.push_back(key("ai.reject", "x"));
    }
    items.push_back(MenuItem::line());
    items.push_back(submenu(ui.tr("Mouse tool", "鼠标工具"), "cursor", {key("tool.select", "cursor"), key("tool.draw", "pencil-simple"), key("tool.erase", "eraser"), key("tool.split", "knife"), key("tool.mute", "speaker-slash")}));
    items.push_back(key("typing_keyboard", "keyboard", ui.editor().typingKeyboard));
    const auto now = ui.engine().settings();
    items.push_back(key("transport.metronome", "metronome", now.metronome));
    std::vector<MenuItem> countIn;
    for (int bars = 0; bars <= 4; ++bars) {
        countIn.push_back(item(bars == 0 ? ui.tr("Off", "无") : std::to_string(bars) + (bars == 1 ? ui.tr(" bar", " 小节") : ui.tr(" bars", " 小节")), {}, [u, bars] { u->run("metronome_toggle", {{"count_in", bars}}); }));
        countIn.back().checked = bars == now.countInBars;
    }
    items.push_back(submenu(ui.tr("Count-in before recording", "录音预备拍"), "timer", std::move(countIn)));
    items.push_back(commandItem(ui, "panic", Json::object(), "speaker-x"));
    items.push_back(MenuItem::line());
    items.push_back(commandItem(ui, "plugin_scan", Json::object(), "plugs"));
    for (const auto& page : kPages) {
        items.push_back(item(ui.tr(page[1], page[2]), {}, [u, name = page[0]] { u->window.showSettings(name); }));
        items.back().enabled = ui.window.onSettings != nullptr;
    }
    items.push_back(key("settings.open", "gear-six"));
    return items;
}

std::vector<MenuItem> MenuBar::helpItems() {
    UiContext* const u = &ui;
    const auto page = [&](const char* en, const char* zh, const char* icon, const char* name) {
        MenuItem m = item(ui.tr(en, zh), icon, [u, name] { u->window.showSettings(name); });
        m.enabled = ui.window.onSettings != nullptr;
        return m;
    };
    return {key("shortcuts.open", "keyboard"), windowItem("Welcome...", "欢迎页…", "cat", ui.window.onWelcome), MenuItem::line(), page("Connect Claude Code or another AI...", "连接 Claude Code 等 AI…", "robot", "ai"), MenuItem::line(),
            page("About Bitlody", "关于 Bitlody", "info", "about")};
}

}  // namespace bitlody::ui::topbar
