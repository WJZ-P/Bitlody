// The line at the bottom of the window. Left: the song or, when something is selected, the selection. Middle: the hint
// for what is under the pointer, when it is too long for its line at the top. Right: the audio device, MIDI, connected AIs, whether the work is saved, and the size
// of the interface. A click opens the settings of what was clicked.
#include "engine/Engine.h"
#include "ui/Overlay.h"
#include "ui/Panels.h"
#include "ui/controls/TextField.h"
#include "ui/overlay/Shortcuts.h"
#include "ui/statusbar/Connections.h"
#include "ui/statusbar/Facts.h"
#include "ui/statusbar/HintText.h"
#include "ui/statusbar/SaveState.h"
#include "ui/statusbar/StatusItem.h"

#include <juce_events/juce_events.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui {

namespace {

using namespace statusbar;
namespace fonts = gfx::fonts;

constexpr int kPollsPerSecond = 15, kSlowEvery = 7;             // every seventh look is a thorough one
constexpr int kLeft = 14, kRight = 5, kBetween = 4, kHintGap = 26;
constexpr double kDropoutsStay = 10.0;                          // seconds a dropout is mentioned; the tooltip counts all of them
constexpr double kNotDuringStart = 3.0;                         // opening a device always costs a few
constexpr int kZooms[] = {75, 90, 100, 110, 125, 150, 175, 200};

double seconds() { return juce::Time::getMillisecondCounterHiRes() * 0.001; }

MenuItem entry(std::string text, std::string icon, std::function<void()> action) {
    MenuItem m;
    m.text = std::move(text);
    m.icon = std::move(icon);
    m.action = std::move(action);
    return m;
}

const char* showInFolderText(const UiContext& ui) {
#if JUCE_WINDOWS
    return ui.tr("Show in Explorer", "在资源管理器中显示");
#elif JUCE_MAC
    return ui.tr("Show in Finder", "在访达中显示");
#else
    return ui.tr("Show in the file manager", "在文件管理器中显示");
#endif
}

class StatusBar final : public View, private juce::Timer {
public:
    explicit StatusBar(UiContext& context);

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override { arrange(); }
    void visibilityChanged() override;
    std::string hintText() override { return overFacts_ ? details_ : std::string(); }
    void mouseMove(const juce::MouseEvent& e) override { hoverFacts(e.position.x < static_cast<float>(hint_.getX() - kHintGap / 2)); }
    void mouseExit(const juce::MouseEvent& e) override { hoverFacts(false); View::mouseExit(e); }

private:
    void timerCallback() override;
    void lookAround();                      // the slower questions
    void showAudio();
    void showSaved();
    void showZoom();
    void refreshAll();
    void readFacts();
    void arrange();
    void hoverFacts(bool on);

    void saveClicked();
    void openSaveMenu(float x, float y);
    void openMidiMenu(float x, float y);
    void openAiMenu(float x, float y);
    void openZoomMenu();
    void openMenu(StatusItem& from, std::vector<MenuItem> items, float x, float y);

    StatusItem audio_, midi_, ai_, saved_, zoom_;
    const std::array<StatusItem*, 5> items_{&audio_, &midi_, &ai_, &saved_, &zoom_};        // from left to right
    HintText hint_{ui};
    SaveState saving_{ui};

    // Left end
    std::string facts_, before_, details_;
    bool selection_ = false, overFacts_ = false, factsStale_ = true;
    Progress turn_{0.22f};                  // from the song to the selection and back

    // What was seen last
    AudioFacts audioFacts_;
    MidiFacts midiFacts_;
    AiFacts aiFacts_;
    std::optional<SaveState::State> savedState_;
    bool savedStale_ = false;               // looked at in the next frame: while a change is announced it does not count yet
    std::uint32_t midiCount_ = 0;
    int polls_ = 0, recentDropouts_ = 0;
    double lastDropout_ = 0.0;
    const double started_ = seconds();
    std::optional<bool> chinese_;
    std::vector<Connection> connections_;
};

StatusBar::StatusBar(UiContext& context) : View(context), audio_(context, "status.audio"), midi_(context, "status.midi"), ai_(context, "status.ai"), saved_(context, "status.saved"), zoom_(context, "status.zoom") {
    id = "status_bar";
    audio_.onClick = [this] { ui.window.showSettings("audio"); };
    midi_.onClick = [this] { ui.window.showSettings("midi"); };
    midi_.onMenu = [this](float x, float y) { openMidiMenu(x, y); };
    ai_.onClick = [this] { ui.window.showSettings("ai"); };
    ai_.onMenu = [this](float x, float y) { openAiMenu(x, y); };
    saved_.onClick = [this] { saveClicked(); };
    saved_.onMenu = [this](float x, float y) { openSaveMenu(x, y); };
    zoom_.onClick = [this] { openZoomMenu(); };
    for (StatusItem* i : items_) addAndMakeVisible(*i);
    addAndMakeVisible(hint_);

    const auto stale = [this] { factsStale_ = true; requestFrame(); };
    connections_.push_back(ui.doc().changed.connect([stale](const DocumentChange&) { stale(); }));
    connections_.push_back(ui.editor().changed.connect(stale));
    connections_.push_back(saving_.changed.connect([this] { savedStale_ = true; requestFrame(); }));
    connections_.push_back(ui.engine().midi().devicesChanged.connect([this] { lookAround(); }));
    connections_.push_back(ui.session.activity().changed.connect([this](const Activity&) {
        const auto& items = ui.session.activity().items();
        ai_.setBusy(std::any_of(items.rbegin(), items.rend(), [](const Activity& a) { return a.running; }));
        ai_.blink();
    }));
    connections_.push_back(ui.session.settings().changed.connect([this](const std::string& key) { if (key == "ui.zoom") showZoom(); }));
    midiCount_ = ui.engine().midi().activity();
    audioFacts_.dropouts = ui.engine().dropouts();
    startTimerHz(kPollsPerSecond);
}

void StatusBar::visibilityChanged() {
    if (isVisible()) startTimerHz(kPollsPerSecond);
    else stopTimer();
}

// ---------------------------------------------------------------------------------------- looking around
// Keys, dropouts and the autosave send no signals. Asking costs nothing, and a frame is only made for news.
void StatusBar::timerCallback() {
    if (const auto count = ui.engine().midi().activity(); count != midiCount_) {
        midiCount_ = count;
        midi_.blink();
    }
    if (++polls_ % kSlowEvery == 0) lookAround();
}

void StatusBar::lookAround() {
    if (!chinese_) return;                              // before the first frame
    if (auto now = readAudio(ui); !(now == audioFacts_)) {
        // The count of a device starts again when another one is opened.
        const int more = now.dropouts - audioFacts_.dropouts;
        if (more > 0 && now.device == audioFacts_.device && seconds() - started_ > kNotDuringStart) {
            recentDropouts_ += more;
            lastDropout_ = seconds();
            audio_.blink();
        }
        audioFacts_ = std::move(now);
        showAudio();
    }
    if (recentDropouts_ > 0 && seconds() - lastDropout_ > kDropoutsStay) {
        recentDropouts_ = 0;
        showAudio();
    }
    if (auto now = readMidi(ui); !(now == midiFacts_)) {
        // Somebody has just plugged in a keyboard.
        if (now.devices.size() > midiFacts_.devices.size()) midi_.celebrate();
        midiFacts_ = std::move(now);
        midi_.setLook(midiLook(ui, midiFacts_));
        midi_.setTip(midiTip(midiFacts_));
        arrange();
    }
    if (auto now = readAi(ui); !(now == aiFacts_)) {
        if (now.clients.size() > aiFacts_.clients.size()) ai_.celebrate();
        aiFacts_ = std::move(now);
        ai_.setLook(aiLook(ui, aiFacts_));
        ai_.setTip(aiTip(aiFacts_));
        arrange();
    }
    saving_.poll();
}

void StatusBar::showAudio() {
    audio_.setLook(audioLook(ui, audioFacts_, recentDropouts_));
    audio_.setTip(audioTip(audioFacts_));
    arrange();
}

void StatusBar::showSaved() {
    const auto state = saving_.state();
    StatusItem::Look look;
    Caption tip;
    const auto& keys = shortcuts(ui);
    switch (state) {
        case SaveState::State::fresh:
            look.icon = "file";
            look.text = ui.tr("New song", "新工程");
            tip = {"Nothing to save yet", "还没有要保存的内容"};
            break;
        case SaveState::State::saved: {
            look.icon = "check";
            look.text = ui.tr("Saved", "已保存");
            const auto path = fromJuce(ui.session.songFile().getFullPathName());
            tip = Caption(path);
            break;
        }
        case SaveState::State::kept: {
            look.icon = "floppy-disk";
            look.text = ui.tr("Autosaved", "已自动保存");
            const auto time = fromJuce(saving_.keptAt().formatted("%H:%M"));
            tip = {"A copy was made at " + time + " in case of a crash · Click to save the song", time + " 自动存了一份，以防崩溃 · 点击保存工程"};
            break;
        }
        case SaveState::State::changed:
            look.icon = "floppy-disk";
            look.text = ui.tr("Unsaved", "未保存");
            tip = {"There are changes that are not saved · Click to save the song", "有改动还没有保存 · 点击保存工程"};
            break;
    }
    if (state == SaveState::State::kept || state == SaveState::State::changed) tip = {keys.tip(tip.en, "song.save"), keys.tip(tip.zh, "song.save")};
    saved_.setLook(std::move(look));
    saved_.setTip(std::move(tip));
    // The work is safe: that deserves to be seen.
    if (state == SaveState::State::saved && savedState_ && *savedState_ != SaveState::State::saved && *savedState_ != SaveState::State::fresh) saved_.celebrate();
    savedState_ = state;
    arrange();
}

void StatusBar::showZoom() {
    StatusItem::Look look;
    look.icon = "magnifying-glass";
    look.text = look.brief = std::to_string(juce::roundToInt(100.0f * std::clamp(ui.session.settings().get("ui.zoom", 1.0f), 0.5f, 3.0f))) + "%";
    zoom_.setLook(std::move(look));
    zoom_.setTip({"Size of the interface · Click to choose", "界面大小 · 点击选择"});
    arrange();
}

void StatusBar::refreshAll() {
    chinese_ = ui.chinese;
    factsStale_ = true;
    audioFacts_ = readAudio(ui);
    midiFacts_ = readMidi(ui);
    aiFacts_ = readAi(ui);
    midi_.setLook(midiLook(ui, midiFacts_));
    midi_.setTip(midiTip(midiFacts_));
    ai_.setLook(aiLook(ui, aiFacts_));
    ai_.setTip(aiTip(aiFacts_));
    showAudio();
    showSaved();
    showZoom();
}

// ------------------------------------------------------------------------------------------- left end
void StatusBar::readFacts() {
    factsStale_ = false;
    const Project& song = ui.project();
    std::string text = selectionFacts(ui, song, ui.editor());
    const bool selection = !text.empty();
    if (!selection) text = songFacts(ui, song);
    if (overFacts_) details_ = songDetails(ui, song);
    if (text == facts_) return;
    if (selection != selection_ && !facts_.empty() && !ui.reducedMotion) {
        before_ = std::exchange(facts_, {});
        turn_.restart();
    }
    selection_ = selection;
    facts_ = std::move(text);
    arrange();
}

void StatusBar::hoverFacts(bool on) {
    if (overFacts_ == on) return;
    overFacts_ = on;
    if (on) details_ = songDetails(ui, ui.project());
    requestFrame();
}

// What does not fit says less, one after the other; what the song needs least begins. The hint has the rest.
void StatusBar::arrange() {
    const int w = getWidth(), h = getHeight();
    if (w <= 0 || h <= 0) return;
    using Room = StatusItem::Room;
    std::array<Room, 5> rooms{};
    const auto total = [&] {
        int sum = kRight;
        for (std::size_t i = 0; i < items_.size(); ++i) sum += items_[i]->widthFor(rooms[i]) + (i > 0 ? kBetween : 0);
        return sum;
    };
    const int left = kLeft + static_cast<int>(std::ceil(ui.gfx.text.measure(fonts::small, facts_)));
    static constexpr std::pair<std::size_t, Room> kSteps[] = {{1, Room::brief}, {2, Room::brief}, {0, Room::brief}, {4, Room::picture}, {1, Room::picture}, {2, Room::picture}, {3, Room::picture}, {0, Room::picture}};
    for (const auto& [item, room] : kSteps) {
        if (left + kHintGap + total() <= w) break;
        rooms[item] = room;
    }
    int x = w - total();
    const int items = x;
    for (std::size_t i = 0; i < items_.size(); ++i) {
        const int width = items_[i]->widthFor(rooms[i]);
        items_[i]->setRoom(rooms[i]);
        items_[i]->setBounds(x, 0, width, h);
        x += width + kBetween;
    }
    // Starts at a round place, so that it does not move with every clip that is counted.
    constexpr int kStep = 40;
    const int from = (left + kHintGap + kStep - 1) / kStep * kStep;
    hint_.setBounds(from, 0, std::max(0, items - kHintGap - from), h);
    requestFrame();
}

void StatusBar::tick(double dt) {
    if (chinese_ != ui.chinese) refreshAll();
    if (factsStale_) readFacts();
    if (std::exchange(savedStale_, false)) showSaved();
    if (turn_.step(dt)) requestFrame();
}

void StatusBar::draw(Canvas& c) {
    const Theme& t = theme();
    const float right = static_cast<float>(hint_.getX() - 8);
    const RectF place{static_cast<float>(kLeft), 0.0f, std::max(0.0f, right - static_cast<float>(kLeft)), area().h};
    const auto ink = [&](bool selection) { return selection || overFacts_ ? t.textDim : t.textFaint; };
    if (!turn_.done()) {
        c.setDissolve(turn_.linear());
        c.textIn(fonts::small, place, before_, ink(!selection_));
        c.setDissolve(1.0f - turn_.linear());
    }
    c.textIn(fonts::small, place, facts_, ink(selection_));
    c.setDissolve(0.0f);
}

// ------------------------------------------------------------------------------------------------ clicks
void StatusBar::openMenu(StatusItem& from, std::vector<MenuItem> items, float x, float y) {
    if (ui.overlay != nullptr) ui.overlay->showContextMenu(std::move(items), from, x, y);
}

void StatusBar::saveClicked() {
    if (!ui.doc().isModified()) openSaveMenu(static_cast<float>(saved_.getWidth()) * 0.5f, 0.0f);
    else if (ui.session.songFile() == juce::File()) ui.window.saveSongAs();
    else ui.run("song_save");
}

void StatusBar::openSaveMenu(float x, float y) {
    std::vector<MenuItem> items;
    const auto file = ui.session.songFile();
    if (ui.doc().isModified()) items.push_back(shortcutItem(ui, "song.save", "floppy-disk"));
    items.push_back(shortcutItem(ui, "song.save_as", "file"));
    if (file != juce::File()) {
        items.push_back(MenuItem::line());
        items.push_back(entry(showInFolderText(ui), "folder-open", [file] { file.revealToUser(); }));
    }
    openMenu(saved_, std::move(items), x, y);
}

void StatusBar::openMidiMenu(float x, float y) {
    std::vector<MenuItem> items;
    for (const auto& input : ui.engine().midi().inputs()) {
        if (!input.connected) continue;
        items.push_back(entry(input.name, "piano-keys", [this, id = input.id, on = !input.enabled] { ui.run("midi_input_set", {{"input", id}, {"on", on}}); }));
        items.back().checked = input.enabled;
    }
    if (!items.empty()) items.push_back(MenuItem::line());
    items.push_back(entry(ui.tr("MIDI settings...", "MIDI 设置…"), "gear-six", [this] { ui.window.showSettings("midi"); }));
    openMenu(midi_, std::move(items), x, y);
}

void StatusBar::openAiMenu(float x, float y) {
    std::vector<MenuItem> items;
    if (aiFacts_.server == AiFacts::Server::running) items.push_back(entry(ui.tr("Copy address", "复制连接地址"), "copy", [url = aiFacts_.url] { if (clipboard().write) clipboard().write(url); }));
    items.push_back(entry(ui.tr("AI settings...", "AI 设置…"), "gear-six", [this] { ui.window.showSettings("ai"); }));
    openMenu(ai_, std::move(items), x, y);
}

void StatusBar::openZoomMenu() {
    std::vector<MenuItem> items;
    const int now = juce::roundToInt(100.0f * ui.session.settings().get("ui.zoom", 1.0f));
    for (const int percent : kZooms) {
        items.push_back(entry(std::to_string(percent) + "%", {}, [this, percent] { ui.session.settings().set("ui.zoom", percent / 100.0); }));
        items.back().checked = percent == now;
    }
    items.push_back(MenuItem::line());
    for (const char* action : {"ui.zoom_in", "ui.zoom_out", "ui.zoom_auto"}) items.push_back(shortcutItem(ui, action));
    openMenu(zoom_, std::move(items), static_cast<float>(zoom_.getWidth()) * 0.5f, 0.0f);
}

}  // namespace

std::unique_ptr<View> createStatusBar(UiContext& ui) { return std::make_unique<StatusBar>(ui); }

}  // namespace bitlody::ui
