#include "ui/topbar/TopBar.h"

#include "core/Edit.h"
#include "ui/controls/Paint.h"
#include "ui/song/SongMenus.h"
#include "ui/topbar/ExportDialog.h"
#include "ui/topbar/History.h"
#include "ui/topbar/Pickers.h"
#include "ui/topbar/Text.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui::topbar {

namespace {

constexpr int kPollsPerSecond = 12, kPollsPerSample = 6;
constexpr float kQuiet = 0.0005f;                            // peaks below are not worth a frame

}  // namespace

// The dark face behind the values.
class TopBar::Display final : public View {
public:
    explicit Display(UiContext& context) : View(context) { id = "topbar.display"; }
    void draw(Canvas& c) override { c.box(area(), theme().lcd, 7.0f); }
};

TopBar::TopBar(UiContext& context)
    : View(context), state_(context), source_(context.engine()), logo_(context, state_), menus_(context, state_, *this),
      undo_(context, "arrow-counter-clockwise", {}, Button::Look::flat), redo_(context, "arrow-clockwise", {}, Button::Look::flat), history_(context, "clock-counter-clockwise", {}, Button::Look::flat),
      hintLine_(context), stop_(context, "stop.fill", {}), play_(context, state_), record_(context, state_), loop_(context, "repeat", {}), metronome_(context, state_),
      follow_(context, "arrow-line-down"), typing_(context, "keyboard"), display_(std::make_unique<Display>(context)),
      position_(context, state_, context.session.settings().get(kClockFirst, false)), clock_(context, state_, !position_.isClock()), tempo_(context, state_), meter_(context, state_), key_(context, state_),
      soloLamp_(context, "S", Tint(&Theme::solo)), muteLamp_(context, "M", Tint(&Theme::mute)), sound_(context, source_), master_(context, source_),
      export_(context, {"Export", "导出"}, "export"), browser_(context, "folder-open"), dock_(context, "piano-roll"), mixer_(context, "faders"), ai_(context, "bitlody-note") {
    id = "topbar";
    UiContext* const u = &ui;

    // ---- Names, by which tests and AIs find the controls
    logo_.id = "topbar.cat";           // Stable automation id, independent of the artwork.
    undo_.id = "topbar.undo";
    redo_.id = "topbar.redo";
    history_.id = "topbar.history";
    hintLine_.id = "topbar.hint";
    stop_.id = "transport.stop";
    play_.id = "transport.play";
    record_.id = "transport.record";
    loop_.id = "transport.loop";
    metronome_.id = "transport.metronome";
    follow_.id = "transport.follow";
    typing_.id = "transport.typing";
    position_.id = "display.position";
    clock_.id = "display.time";
    tempo_.id = "display.tempo";
    meter_.id = "display.meter";
    key_.id = "display.key";
    soloLamp_.id = "topbar.clear_solo";
    muteLamp_.id = "topbar.clear_mute";
    export_.id = "topbar.export";
    browser_.id = "topbar.browser";
    dock_.id = "topbar.dock";
    mixer_.id = "topbar.mixer";
    ai_.id = "topbar.ai";

    // ---- What they do. Everything of the transport acts when the button goes down.
    logo_.onClick = [this] {
        if (ui.askAi) ui.askAi({}, {});
        else toggle(&EditorState::aiPanelOpen);
    };
    undo_.onClick = [u] { u->run("edit_undo"); };
    redo_.onClick = [u] { u->run("edit_redo"); };
    history_.onClick = [this] { openHistory(); };
    undo_.onMenu = redo_.onMenu = [this](float, float) { openHistory(); };
    menus_.onHistory = history_.onClick;
    menus_.onExportMidi = [u] { showExportDialog(*u, ExportPage::midi); };
    stop_.onClick = [u] { u->run("transport_stop"); };
    play_.onPress = [this] {
        if (const auto action = actionFor("transport.play")) action();           // the setting decides where it stops
        else ui.run("transport_toggle");
    };
    record_.onPress = [u] { u->run("transport_record"); };
    loop_.onClick = [u] { u->run("loop_toggle"); };
    metronome_.onClick = [u] { u->run("metronome_toggle"); };
    follow_.onClick = [this] { toggle(&EditorState::followPlayhead); };
    typing_.onClick = [this] { toggle(&EditorState::typingKeyboard); };
    for (Button* b : {static_cast<Button*>(&stop_), static_cast<Button*>(&loop_), static_cast<Button*>(&follow_), static_cast<Button*>(&typing_)}) b->fireOnPress = true;
    play_.onMenu = [this](float x, float y) { ui.overlay->showContextMenu(playMenu(), play_, x, y); };
    record_.onMenu = [this](float x, float y) { ui.overlay->showContextMenu(recordMenu(), record_, x, y); };
    loop_.onMenu = [this](float x, float y) { ui.overlay->showContextMenu(loopMenu(), loop_, x, y); };
    metronome_.onMenu = [this](float, float) { showMetronomeOptions(ui, metronome_, metronome_.area()); };
    position_.onSwitch = clock_.onSwitch = [this] { swapPositions(); };
    soloLamp_.onToggle = [this](bool) { clearSolo(); };
    muteLamp_.onToggle = [this](bool) { clearMute(); };
    export_.onClick = [u] { showExportDialog(*u); };
    browser_.onClick = [this] { toggle(&EditorState::browserOpen); };
    dock_.onClick = [this] { toggleDock(false); };
    mixer_.onClick = [this] { toggleDock(true); };
    ai_.onClick = [this] { toggle(&EditorState::aiPanelOpen); };
    ai_.tint = Tint(&Theme::ai);
    ai_.fills = true;
    typing_.fills = true;                                    // letters do something else while it is on
    hintLine_.idle = [this]() -> const HintLine::Line& { return idleLine(); };

    for (Readout* value : {static_cast<Readout*>(&position_), static_cast<Readout*>(&clock_), static_cast<Readout*>(&tempo_), static_cast<Readout*>(&meter_), static_cast<Readout*>(&key_)}) display_->addAndMakeVisible(*value);
    for (std::size_t i = 0; i < kParts; ++i) addAndMakeVisible(*viewOf(static_cast<Part>(i)));

    connections_.push_back(ui.watch->songChanged.connect([this](const DocumentChange& change, const ProjectDiff*) { songChanged(change); }));
    connections_.push_back(ui.watch->proposalChanged.connect([u] { u->requestFrame(); }));
    connections_.push_back(ui.editor().changed.connect([this] {
        if (const DockTab tab = ui.editor().dock; tab != DockTab::none && tab != DockTab::mixer) lastEditor_ = tab;
        requestFrame();
    }));
    connections_.push_back(ui.session.activity().changed.connect([u](const Activity&) { u->requestFrame(); }));
    connections_.push_back(ui.session.songFileChanged.connect([u] { u->requestFrame(); }));
    if (const DockTab tab = ui.editor().dock; tab != DockTab::none && tab != DockTab::mixer) lastEditor_ = tab;
    startTimerHz(kPollsPerSecond);
}

TopBar::~TopBar() = default;

View* TopBar::viewOf(Part part) noexcept {
    switch (part) {
        case Part::logo: return &logo_;
        case Part::menus: return &menus_;
        case Part::undo: return &undo_;
        case Part::redo: return &redo_;
        case Part::history: return &history_;
        case Part::hint: return &hintLine_;
        case Part::stop: return &stop_;
        case Part::play: return &play_;
        case Part::record: return &record_;
        case Part::loop: return &loop_;
        case Part::metronome: return &metronome_;
        case Part::follow: return &follow_;
        case Part::typing: return &typing_;
        case Part::display: return display_.get();
        case Part::soloLamp: return &soloLamp_;
        case Part::muteLamp: return &muteLamp_;
        case Part::sound: return &sound_;
        case Part::master: return &master_;
        case Part::exporter: return &export_;
        case Part::browser: return &browser_;
        case Part::dock: return &dock_;
        case Part::mixer: return &mixer_;
        case Part::ai: return &ai_;
        case Part::count: break;
    }
    return &logo_;
}

// ----------------------------------------------------------------------------------------- layout
float TopBar::barHeight() const noexcept { return static_cast<float>(std::min(getHeight(), metrics::topBar)); }

bool TopBar::hitTest(int, int y) { return static_cast<float>(y) < barHeight(); }

void TopBar::resized() { placeParts(); }

void TopBar::placeParts() {
    if (getWidth() <= 0) return;
    Measures measures;
    measures.menuText = menus_.widthWith(0);
    measures.exportText = export_.idealWidth();
    layout_ = layOut(getWidth(), static_cast<int>(barHeight()), measures);
    menus_.setGap(layout_.menuGap);
    for (std::size_t i = 0; i < kParts; ++i) {
        View* const view = viewOf(static_cast<Part>(i));
        view->setVisible(layout_.has(static_cast<Part>(i)));
        view->setBounds(layout_[static_cast<Part>(i)]);
    }
    menus_.resized();                                        // the language may have changed without the bounds
    export_.setText(layout_.exportText ? Caption("Export", "导出") : Caption());
    // The values side by side; Tab goes round those that there is room for.
    const std::pair<Readout*, int> values[] = {{&position_, layout_.positionWidth}, {&clock_, layout_.secondPosition ? layout_.clockWidth : 0}, {&tempo_, layout_.tempoWidth}, {&meter_, layout_.meterWidth}, {&key_, layout_.keyWidth}};
    int x = 7;
    Readout *first = nullptr, *last = nullptr;
    for (const auto& [value, width] : values) {
        value->setVisible(width > 0);
        value->setBounds(x, 0, width, display_->getHeight());
        x += width;
        if (width == 0) continue;
        if (first == nullptr) first = value;
        if (last != nullptr) {
            last->next = value;
            value->previous = last;
        }
        last = value;
    }
    last->next = first;
    first->previous = last;
    requestFrame();
}

// ------------------------------------------------------------------------------------------ texts
void TopBar::updateTexts() {
    const Shortcuts& keys = shortcuts(ui);
    if (keysOf_ != &keys) {                                  // the overlay arrives after this bar
        keysOf_ = &keys;
        idle_.text.clear();
        keysChanged_ = shortcuts(ui).changed.connect([this] { textsFor_ = 0; idle_.text.clear(); requestFrame(); });
    }
    const auto text = [&](View& view, const char* id, const std::string& name, const std::string& hint) {
        view.tooltip = id != nullptr ? keys.tip(name, id) : name;
        view.hint = hint.empty() ? name : name + " · " + hint;
    };
    const std::string undo = undoLabel(ui), redo = redoLabel(ui), colon = ui.tr(": ", "：");
    text(undo_, "edit.undo", undo.empty() ? std::string(ui.tr("Undo", "撤销")) : ui.tr("Undo", "撤销") + colon + undo, undo.empty() ? ui.tr("Nothing to undo", "没有可撤销的步骤") : ui.tr("Right-click for the history", "右键看历史"));
    text(redo_, "edit.redo", redo.empty() ? std::string(ui.tr("Redo", "重做")) : ui.tr("Redo", "重做") + colon + redo, redo.empty() ? ui.tr("Nothing to redo", "没有可重做的步骤") : ui.tr("Right-click for the history", "右键看历史"));
    text(history_, nullptr, ui.tr("History", "历史"), ui.tr("Every step, by you or by an AI · Click one to go back to it", "你和 AI 做的每一步 · 点一步就回到那时"));
    text(stop_, "transport.stop", ui.tr("Stop", "停止"), ui.tr("Once more: back to where playback began, then to the start of the song", "再按回到起播处，再按回到歌曲开头"));
    text(play_, "transport.play", ui.tr("Play or stop", "播放/停止"), {});
    text(record_, "transport.record", ui.tr("Record", "录音"), {});
    play_.hint.clear();                                      // these two say what they would do right now
    record_.hint.clear();
    text(loop_, "transport.loop", ui.tr("Loop", "循环"), ui.tr("Without a range it takes the selection or four bars · Right-click for more", "没有循环区时取所选范围或 4 小节 · 右键更多"));
    metronome_.tooltip = keys.tip(ui.tr("Metronome", "节拍器"), "transport.metronome");
    text(follow_, "transport.follow", ui.tr("Follow the playhead", "跟随播放头"), ui.tr("The view moves along while playing", "播放时画面跟着走"));
    text(typing_, "typing_keyboard", ui.tr("Typing keyboard", "键盘演奏"), ui.tr("Play notes with the letters of the computer keyboard", "用电脑键盘弹音符"));
    position_.tooltip = keys.tip(ui.tr("Position", "位置"), "transport.edit_position");
    tempo_.tooltip = keys.tip(ui.tr("Tempo", "速度"), "transport.edit_tempo");
    text(export_, "song.export", ui.tr("Export", "导出"), ui.tr("As audio, as stems or as MIDI", "导出为音频、分轨或 MIDI"));
    text(browser_, "view.browser", ui.tr("Browser", "浏览器"), ui.tr("Instruments, sounds and plug-ins", "乐器、声音和插件"));
    text(dock_, "view.dock", ui.tr("Editors", "编辑器"), ui.tr("Piano roll, steps and devices below", "下方的卷帘、步进和设备"));
    text(mixer_, "view.mixer", ui.tr("Mixer", "混音台"), {});
    text(ai_, "view.ai_panel", ui.tr("AI panel", "AI 面板"), ui.tr("Chat, what the AI did, and what it proposes", "聊天、AI 做过的事和它的建议"));
    soloLamp_.tooltip = ui.tr("Switch off all solos", "取消全部独奏");
    muteLamp_.tooltip = ui.tr("Switch off all mutes", "取消全部静音");
    soloLamp_.hint = state_.solos() == 0 ? ui.tr("No track is soloed", "没有独奏的轨道") : std::to_string(state_.solos()) + ui.tr(" soloed · Only these are heard · Click to switch off all", " 条轨道在独奏 · 只听得到它们 · 点击全部取消");
    muteLamp_.hint = state_.mutes() == 0 ? ui.tr("No track is muted", "没有静音的轨道") : std::to_string(state_.mutes()) + ui.tr(" muted · Click to switch on all", " 条轨道被静音 · 点击全部恢复");
}

const HintLine::Line& TopBar::idleLine() {
    const auto& now = state_.transport();
    const Activity* const working = workingAi(ui);
    Situation s;
    s.revision = ui.doc().revision();
    s.activity = working != nullptr ? working->id : 0;
    s.countIn = now.countIn > 0;
    s.recordedTo = now.recording || s.countIn ? state_.playhead() / kTicks16th : -1;
    s.octave = ui.editor().typingKeyboard ? ui.editor().typingOctave : -1;
    s.chinese = ui.chinese;
    if (idle_.text.empty() || !(s == situation_)) {
        situation_ = s;
        idle_ = writeIdleLine();
    }
    return idle_;
}

HintLine::Line TopBar::writeIdleLine() const {
    const Shortcuts& keys = shortcuts(ui);
    HintLine::Line line;
    const auto& now = state_.transport();
    if (now.recording || now.countIn > 0) {
        const std::string tracks = recordingTracks(ui), stop = keys.text("transport.play");
        line.text = now.countIn > 0 ? std::string(ui.tr("Counting in for ", "预备拍，准备录 ")) + tracks : std::string(ui.tr("Recording ", "录音中 ")) + tracks + " " + state_.map().format(state_.playhead());
        line.text += " · " + (stop.empty() ? std::string() : stop + ui.tr(" stops", " 停止") + " · ") + ui.tr("Loop passes are layered", "循环时叠加");
        line.icon = "record.fill";
        line.tint = &Theme::record;
        line.strong = true;
        return line;
    }
    if (const Activity* const a = workingAi(ui)) {
        line.text = a->client + ui.tr(" is working", " 正在工作") + " · " + a->title;
        line.icon = "sparkle";
        line.tint = &Theme::ai;
        line.strong = true;
        return line;
    }
    if (ui.editor().typingKeyboard) {
        const int octave = ui.editor().typingOctave;
        line.text = std::string(ui.tr("Typing keyboard C", "键盘演奏 C")) + std::to_string(octave) + "–E" + std::to_string(octave + 2) + ui.tr(" · - = octave · Shift+letter for shortcuts", " · - = 换八度 · Shift+字母用快捷键");
        if (const std::string off = keys.text("typing_keyboard"); !off.empty()) line.text += " · " + off + ui.tr(" off", " 关闭");
        line.icon = "keyboard";
        line.tint = &Theme::accent;
        return line;
    }
    if (const std::string last = undoLabel(ui); !last.empty()) {
        const Actor& who = ui.doc().history()[ui.doc().historyPosition() - 1].actor;
        line.text = (who.isAi() ? who.name + ui.tr(": ", "：") : std::string(ui.tr("Last step: ", "上一步："))) + last;
        if (const std::string undo = keys.text("edit.undo"); !undo.empty()) line.text += " · " + undo + ui.tr(" takes it back", " 撤销");
        if (who.isAi()) {
            line.icon = "sparkle";
            line.tint = &Theme::ai;
        }
        return line;
    }
    line.text = ui.tr("Point at anything to see what it does", "把指针放在任何东西上，这里会说明怎么用");
    return line;
}

// ------------------------------------------------------------------------------------------ frame
void TopBar::draw(Canvas& c) {
    const Theme& t = theme();
    const float w = area().w, h = barHeight();
    c.gradient({0.0f, 0.0f, w, h}, t.panel.lighter(0.05f), t.panel);
    c.rect({0.0f, h - c.hairline(), w, c.hairline()}, t.line);
}

void TopBar::tick(double) {
    state_.update();
    clickWhileRecording();
    drawn_ = state_.transport();
    if (state_.isRunning()) requestFrame();
    if (chinese_ != ui.chinese || !placed_) {
        chinese_ = ui.chinese;
        placed_ = true;
        textsFor_ = 0;
        master_.languageChanged();
        placeParts();
    }
    if (textsFor_ != ui.doc().revision() || keysOf_ != &shortcuts(ui)) {
        textsFor_ = ui.doc().revision();
        updateTexts();
    }

    const EditorState& e = ui.editor();
    undo_.setEnabled(ui.doc().canUndo());
    redo_.setEnabled(ui.doc().canRedo());
    loop_.setOn(ui.project().loop.enabled);
    follow_.setOn(e.followPlayhead);
    typing_.setOn(e.typingKeyboard);
    soloLamp_.setOn(state_.solos() > 0);
    muteLamp_.setOn(state_.mutes() > 0);
    soloLamp_.setEnabled(state_.solos() > 0);
    muteLamp_.setEnabled(state_.mutes() > 0);
    browser_.setOn(e.browserOpen);
    mixer_.setOn(e.dock == DockTab::mixer);
    dock_.setOn(showsEditor());
    ai_.setOn(e.aiPanelOpen);
    ai_.setNews(!e.aiPanelOpen && ui.session.proposals().pending() != nullptr);

    // Anything the user does keeps the logo awake.
    if (ui.hovered != lastHovered_ || ui.pressed != nullptr) {
        lastHovered_ = ui.hovered;
        logo_.wakeUp();
    }
}

void TopBar::timerCallback() { poll(); }

void TopBar::poll() {
    clickWhileRecording();
    const auto now = ui.engine().transport();
    const auto level = source_.level();
    // The keys that are held light up in the hint line, wherever the pointer is.
    const int modifiers = juce::ModifierKeys::currentModifiers.getRawFlags() & juce::ModifierKeys::allKeyboardModifiers;
    if (std::exchange(modifiers_, modifiers) != modifiers && !ui.hint.empty()) requestFrame();
    bool fresh = now.playing != drawn_.playing || now.recording != drawn_.recording || now.countIn != drawn_.countIn || std::abs(now.tick - drawn_.tick) >= 1.0;
    fresh = fresh || std::max(level.peakL, level.peakR) > kQuiet || metronome_.isOn() != ui.engine().settings().metronome;
    if (++polls_ % kPollsPerSample == 0 && master_.sample()) fresh = true;
    if (fresh) requestFrame();
}

void TopBar::songChanged(const DocumentChange& change) {
    logo_.wakeUp();
    if (change.kind == DocumentChange::Kind::load || !change.before) {
        master_.songChanged();
        return;
    }
    const Project &before = *change.before, &after = *change.after;
    const bool ai = change.actor.isAi();
    const Tick at = state_.playhead();
    if (before.tempo.size() != after.tempo.size() || SongState::tempoAt(before, at).bpm != SongState::tempoAt(after, at).bpm) tempo_.flash(ai);
    const Meter &oldMeter = SongState::meterAt(before, at), &newMeter = SongState::meterAt(after, at);
    if (before.meters.size() != after.meters.size() || oldMeter.num != newMeter.num || oldMeter.den != newMeter.den) meter_.flash(ai);
    if (before.key.root != after.key.root || before.key.scale != after.key.scale) key_.flash(ai);
}

// The metronome itself knows nothing of recordings, so it is switched on for as long as one lasts.
void TopBar::clickWhileRecording() {
    const auto now = ui.engine().transport();
    const bool recording = now.recording || now.countIn > 0;
    if (recording == std::exchange(recording_, recording)) return;
    auto settings = ui.engine().settings();
    if (recording) {
        if (settings.metronome || !ui.session.settings().get(kClickWhileRecording, false)) return;
        clickIsOurs_ = settings.metronome = true;
    } else {
        if (!std::exchange(clickIsOurs_, false)) return;
        settings.metronome = false;
    }
    ui.engine().setSettings(settings);
}

// ---------------------------------------------------------------------------------------- actions
bool TopBar::keyPressed(const juce::KeyPress& key) { return runShortcut(ui, key, scope::everywhere); }

std::function<void()> TopBar::actionFor(const std::string& id) {
    if (id == "transport.play" || id == "transport.play_return") {
        if (!ui.session.settings().get(kReturnOnStop, false)) return {};         // the commands do it
        return [this, returns = id == "transport.play"] { ui.run(returns ? "transport_toggle_return" : "transport_toggle"); };
    }
    if (id == "transport.edit_tempo") return [this] { tempo_.type(); };
    if (id == "transport.edit_position") return [this] { position_.type(); };
    if (id == "transport.follow") return [this] { toggle(&EditorState::followPlayhead); };
    if (id == "typing_keyboard") return [this] { toggle(&EditorState::typingKeyboard); };
    if (id == "view.browser") return [this] { toggle(&EditorState::browserOpen); };
    if (id == "view.ai_panel") return [this] { toggle(&EditorState::aiPanelOpen); };
    if (id == "view.dock") return [this] { toggleDock(false); };
    if (id == "song.export") return [this] { showExportDialog(ui); };
    if (id == "grid.snap") return [this] { toggle(&EditorState::snap); };
    if (id == "grid.triplets") return [this] { toggle(&EditorState::triplets); };
    const auto setGrid = [this](Tick grid) {
        return [this, grid] {
            ui.editor().grid = grid;
            ui.editor().notify();
        };
    };
    if (id == "grid.adaptive") return setGrid(0);
    for (const GridKey& g : kGridKeys)
        if (id == g.id) return setGrid(kTicksPerBeat * 4 / g.division);
    return {};
}

void TopBar::toggle(bool EditorState::*what) {
    EditorState& e = ui.editor();
    e.*what = !(e.*what);
    e.notify();
}

// The mixer has a switch of its own; in a narrow window it shares that of the editors.
bool TopBar::showsEditor() const { return ui.editor().dock != DockTab::none && (ui.editor().dock != DockTab::mixer || !layout_.has(Part::mixer)); }

void TopBar::toggleDock(bool mixer) {
    EditorState& e = ui.editor();
    const bool shows = mixer ? e.dock == DockTab::mixer : showsEditor();
    e.dock = shows ? DockTab::none : mixer ? DockTab::mixer : lastEditor_;
    e.notify();
}

void TopBar::swapPositions() {
    const bool clock = !position_.isClock();
    position_.setClock(clock);
    clock_.setClock(!clock);
    ui.session.settings().set(kClockFirst, clock);
}

// Below its own button. In a narrow window that has gone, and a popup does not outlive the view it belongs to.
void TopBar::openHistory() {
    View& owner = history_.isVisible() ? static_cast<View&>(history_) : undo_.isVisible() ? static_cast<View&>(undo_) : menus_;
    showHistory(ui, owner, owner.area());
}

void TopBar::clearSolo() {
    Json tracks = Json::array();
    for (const auto& t : ui.project().tracks)
        if (t->solo) tracks.push_back(t->id.str());
    if (!tracks.empty()) ui.run("track_solo", {{"track", std::move(tracks)}, {"on", false}});
}

void TopBar::clearMute() {
    Json tracks = Json::array();
    for (const auto& t : ui.project().tracks)
        if (t->mute) tracks.push_back(t->id.str());
    if (!tracks.empty()) ui.run("track_mute", {{"track", std::move(tracks)}, {"on", false}});
}

// ------------------------------------------------------------------------------------------ menus
std::vector<MenuItem> TopBar::playMenu() {
    UiContext* const u = &ui;
    const LoopRange& loop = ui.project().loop;
    std::vector<MenuItem> items{shortcutItem(ui, "transport.play", "play"), shortcutItem(ui, "transport.play_return", "arrow-bend-up-left"), MenuItem::line()};
    items.push_back(item(ui.tr("Play from the beginning", "从头播放"), "skip-back", [u] { u->run("transport_play", {{"at", "start"}}); }));
    items.push_back(item(ui.tr("Play from the loop start", "从循环起点播放"), "repeat", [u] { u->run("transport_play", {{"at", "loop_start"}}); }));
    items.back().enabled = loop.end > loop.start;
    items.push_back(item(ui.tr("Play from the selection", "从选中处播放"), "selection-plus", [u] { u->run("transport_play", {{"at", "selection"}}); }));
    items.back().enabled = ui.editor().rangeEnd > ui.editor().rangeStart || !ui.editor().clips.empty();
    items.push_back(MenuItem::line());
    const bool returns = ui.session.settings().get(kReturnOnStop, false);
    items.push_back(item(ui.tr("Always return to the start when stopping", "停止后总是回到起播处"), {}, [u, returns] { u->session.settings().set(kReturnOnStop, !returns); }));
    items.back().checked = returns;
    items.push_back(commandItem(ui, "panic", Json::object(), "speaker-x"));
    return items;
}

std::vector<MenuItem> TopBar::loopMenu() {
    UiContext* const u = &ui;
    std::vector<MenuItem> items{shortcutItem(ui, "transport.loop", "repeat"), item(ui.tr("Loop the selection, or four bars from here", "循环所选范围，或从这里起 4 小节"), "selection-plus", [u] { u->run("loop_set"); }), MenuItem::line(),
                                shortcutItem(ui, "loop.start_here", "arrow-line-down"), shortcutItem(ui, "loop.end_here", "arrow-line-up"), MenuItem::line(), shortcutItem(ui, "transport.to_loop_start", "skip-back"), shortcutItem(ui, "transport.to_loop_end", "skip-forward")};
    items[0].checked = ui.project().loop.enabled;
    return items;
}

std::vector<MenuItem> TopBar::recordMenu() {
    UiContext* const u = &ui;
    const int bars = ui.engine().settings().countInBars;
    std::vector<MenuItem> items{shortcutItem(ui, "transport.record", "record"), MenuItem::line()};
    for (int i = 0; i <= 4; ++i) {
        if (i == 3) continue;                                // rarely wanted, and still in the options of the metronome
        const std::string text = i == 0 ? std::string(ui.tr("No count-in", "不数预备拍")) : i == 1 ? std::string(ui.tr("Count in one bar", "预备拍 1 小节")) : ui.tr("Count in ", "预备拍 ") + std::to_string(i) + ui.tr(" bars", " 小节");
        items.push_back(item(text, {}, [u, i] { u->run("metronome_toggle", {{"count_in", i}}); }));
        items.back().checked = i == bars;
    }
    items.push_back(MenuItem::line());
    const bool clicks = ui.session.settings().get(kClickWhileRecording, false);
    items.push_back(item(ui.tr("Always click while recording", "录音时节拍器总是响"), {}, [u, clicks] { u->session.settings().set(kClickWhileRecording, !clicks); }));
    items.back().checked = clicks;
    items.push_back(item(ui.tr("Audio inputs...", "音频输入…"), "microphone", [u] { u->window.showSettings("audio"); }));
    items.back().enabled = ui.window.onSettings != nullptr;
    return items;
}

}  // namespace bitlody::ui::topbar

namespace bitlody::ui {

std::unique_ptr<View> createTopBar(UiContext& ui) { return std::make_unique<topbar::TopBar>(ui); }

}  // namespace bitlody::ui
