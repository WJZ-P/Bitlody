#include "ui/main/MainView.h"

#include "engine/Engine.h"
#include "ui/SongWatch.h"
#include "ui/overlay/AiCursor.h"
#include "ui/overlay/CommandPalette.h"
#include "ui/overlay/Floater.h"
#include "ui/settings/Settings.h"
#include "ui/song/DragItems.h"
#include "ui/song/SongMenus.h"
#include "ui/topbar/ExportDialog.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui {

namespace {

constexpr int kGap = metrics::gap;
constexpr const char* kLayout = "ui.layout";        // settings
constexpr float kCloseDockBelow = 96.0f;            // dragged smaller than this the dock closes
constexpr Tick kTicksPerWhole = kTicksPerBeat * 4;

float number(const Json& j, const char* group, const char* key, float fallback) {
    const auto g = j.find(group);
    if (g == j.end() || !g->is_object()) return fallback;
    const auto v = g->find(key);
    return v != g->end() && v->is_number() ? v->get<float>() : fallback;
}
bool flag(const Json& j, const char* group, const char* key, bool fallback) {
    const auto g = j.find(group);
    if (g == j.end() || !g->is_object()) return fallback;
    const auto v = g->find(key);
    return v != g->end() && v->is_boolean() ? v->get<bool>() : fallback;
}

// "mixer.t4.volume" speaks of t4.
bool speaksOf(const std::string& id, const std::string& object) {
    for (std::size_t at = 0; at <= id.size();) {
        const std::size_t end = std::min(id.find('.', at), id.size());
        if (id.compare(at, end - at, object) == 0) return true;
        at = end + 1;
    }
    return false;
}

const View* findSpeaking(const View& in, const std::string& object) {
    if (speaksOf(in.id, object)) return &in;
    for (const auto* child : in.getChildren())
        if (const auto* v = dynamic_cast<const View*>(child); v != nullptr && v->isVisible())
            if (const View* found = findSpeaking(*v, object)) return found;
    return nullptr;
}

}  // namespace

// Side panels that lie over the middle get a shadow; so it has to be above the middle and below them.
class MainView::Shade final : public View {
public:
    explicit Shade(UiContext& context) : View(context) { setInterceptsMouseClicks(false, false); }
    std::array<const View*, 2> over{};              // null: beside the middle
    void draw(Canvas& c) override {
        for (const View* v : over)
            if (v != nullptr && v->isVisible()) c.shadow(v->areaIn(*this).moved(v->slideX, 4.0f), theme().panelRadius, 22.0f, theme().shadow);
    }
};

MainView::MainView(UiContext& context)
    : View(context), overlay_(context, *this), access_(context.session), typing_(context), files_(context), pointer_(context, *this), browserSplit_(context, true), aiSplit_(context, true), dockSplit_(context, false),
      focus_(context, *this, [this](const juce::Component& c) { return panelOf(c); }, [this](const juce::KeyPress& key) { return firstLook(key); }),
      left_(0.0f, 0.18f, 0.9f), right_(0.0f, 0.18f, 0.9f), dockTop_(0.0f, 0.18f, 0.9f), browserOut_(0.0f, 0.18f, 0.9f), aiOut_(0.0f, 0.18f, 0.9f) {
    id = "main";
    setWantsKeyboardFocus(true);
    toggleFullScreen = [this] {
        auto& desktop = juce::Desktop::getInstance();
        auto* const window = getTopLevelComponent();
        if (window == this || !window->isOnDesktop()) return;
        desktop.setKioskModeComponent(desktop.getKioskModeComponent() == window ? nullptr : window, false);
    };

    // Before the panels, which may ask for all this while they are being built.
    auto& w = ui.window;
    w.onSettings = [this](const std::string& page) { showSettings(page); };
    w.onExport = [this] { exportSong(); };
    w.onImport = [this] { files_.importFiles(); };
    w.onOpenSong = [this] { files_.open(); };
    w.onSafeOpen = [this] { files_.open(true); };
    w.onRecover = [this] { files_.chooseRecovery(); };
    w.onRelink = [this] { files_.locateMissing(); };
    w.onOpenFile = [this](const juce::File& song) { files_.open(song); };
    w.onSaveSongAs = [this] { files_.saveAs(); };
    w.onWelcome = [this] { showWelcome(); };
    w.onPluginWindow = [this](DeviceId device) {
        if (auto* host = dynamic_cast<PluginWindowHost*>(dock_->need(DockTab::devices))) host->openPluginWindow(device);
    };
    ui.session.ui.pluginWindow = [this](DeviceId device, bool open) {
        auto* host = dynamic_cast<PluginWindowHost*>(dock_->need(DockTab::devices));
        if (host == nullptr) return;
        if (open) host->openPluginWindow(device);
        else host->closePluginWindow(device);
    };
    ui.askAi = [this](std::vector<std::string> subject, std::string text) { ask(std::move(subject), std::move(text)); };
    ui.session.ui.reveal = [this](TrackId track, ClipId clip, DeviceId device) { reveal(track, clip, device); };
    loadLayout();

    arrangement_ = createArrangement(ui);
    dock_ = std::make_unique<Dock>(ui);
    dock_->onSelect = [this](DockTab tab) {
        ui.editor().dock = tab;
        ui.editor().notify();
        if (View* p = dock_->panel()) focus_.activate(*p);
    };
    dock_->onToggleOpen = [this] { toggleDock(); };
    dock_->onToggleFull = [this] { toggleFullDock(); };
    shade_ = std::make_unique<Shade>(ui);
    top_ = createTopBar(ui);
    status_ = createStatusBar(ui);
    marks_ = std::make_unique<WindowMarks>(ui);
    makeSplitters();
    // From back to front. The side panels are created when they are first open, right above the shade.
    for (View* v : {arrangement_.get(), static_cast<View*>(dock_.get()), static_cast<View*>(shade_.get()), static_cast<View*>(&browserSplit_), static_cast<View*>(&aiSplit_), static_cast<View*>(&dockSplit_), top_.get(), status_.get(),
                    static_cast<View*>(marks_.get())})
        addAndMakeVisible(*v);
    overlay_.attach();

    tab_ = ui.editor().dock;
    dock_->show(tab_);
    dock_->setFull(sizes_.dockFull);
    dock_->refresh();
    createSidePanels();
    focus_.activate(*arrangement_);

    connections_.push_back(ui.editor().changed.connect([this] { editorChanged(); }));
    connections_.push_back(ui.doc().changed.connect([this](const DocumentChange& change) {
        if (change.kind == DocumentChange::Kind::load) showFirstClip();
        dock_->refresh();
        requestFrame();
    }));
    connections_.push_back(ui.session.activity().changed.connect([this](const Activity& a) { followAi(a); }));
    connections_.push_back(offerInPalette(ui, [this](PaletteOffer& offer) { offerPalette(offer); }));
    showFirstClip();
}

MainView::~MainView() {
    connections_.clear();
    ui.window = {};
    ui.askAi = {};
    ui.session.ui.reveal = {};
    ui.session.ui.pluginWindow = {};
}

// ---------------------------------------------------------------------------------------- layout
void MainView::loadLayout() {
    const Json saved = ui.session.settings().get<Json>(kLayout, Json::object());
    if (!saved.is_object() || saved.empty()) {      // the first start, or whoever built this session has set up the editor state
        auto& e = ui.editor();
        sizes_.browserOpen = e.browserOpen;
        sizes_.aiOpen = e.aiPanelOpen;
        sizes_.dockOpen = e.dock != DockTab::none;
        if (sizes_.dockOpen) lastTab_ = e.dock;
        return;
    }
    sizes_.browser = number(saved, "browser", "width", sizes_.browser);
    sizes_.browserOpen = flag(saved, "browser", "open", true);
    sizes_.ai = number(saved, "ai", "width", sizes_.ai);
    sizes_.aiOpen = flag(saved, "ai", "open", true);
    sizes_.dock = number(saved, "dock", "height", 0.0f);
    sizes_.dockOpen = flag(saved, "dock", "open", true);
    sizes_.dockFull = flag(saved, "dock", "full", false);
    if (const auto dock = saved.find("dock"); dock != saved.end() && dock->is_object())
        if (const auto tab = dock->find("tab"); tab != dock->end() && tab->is_string()) lastTab_ = parseDockTab(tab->get<std::string>()).value_or(DockTab::pianoRoll);
    if (lastTab_ == DockTab::none) lastTab_ = DockTab::pianoRoll;
    auto& e = ui.editor();
    e.browserOpen = sizes_.browserOpen;
    e.aiPanelOpen = sizes_.aiOpen;
    e.dock = sizes_.dockOpen ? lastTab_ : DockTab::none;
    e.notify();
}

void MainView::saveLayout() {
    ui.session.settings().set(kLayout, {{"browser", {{"open", sizes_.browserOpen}, {"width", sizes_.browser}}},
                                        {"ai", {{"open", sizes_.aiOpen}, {"width", sizes_.ai}}},
                                        {"dock", {{"open", sizes_.dockOpen}, {"tab", toString(lastTab_)}, {"height", sizes_.dock}, {"full", sizes_.dockFull}}}});
}

void MainView::createSidePanels() {
    constexpr int kAboveShade = 3;
    if (sizes_.browserOpen && browser_ == nullptr) {
        browser_ = createBrowser(ui);
        addChildComponent(*browser_, kAboveShade);
    }
    if (sizes_.aiOpen && ai_ == nullptr) {
        // The panel puts its own function there; the one of the window stays in front of it and opens the panel first.
        const auto own = std::exchange(ui.askAi, nullptr);
        ai_ = createAiPanel(ui);
        askPanel_ = std::exchange(ui.askAi, own);
        addChildComponent(*ai_, kAboveShade);
    }
}

void MainView::editorChanged() {
    const auto& e = ui.editor();
    const bool newTab = e.dock != tab_;
    if (newTab || e.browserOpen != sizes_.browserOpen || e.aiPanelOpen != sizes_.aiOpen) {
        tab_ = e.dock;
        if (tab_ != DockTab::none) {
            lastTab_ = tab_;
            dock_->show(tab_);
        }
        sizes_.dockOpen = tab_ != DockTab::none;
        sizes_.browserOpen = e.browserOpen;
        sizes_.aiOpen = e.aiPanelOpen;
        createSidePanels();
        refreshPlan(true);
        saveLayout();
        // An editor that somebody has opened also gets the keyboard, but an AI never takes it away from the user.
        const Activity* const latest = ui.session.activity().latest();
        if (newTab && dock_->panel() != nullptr && tab_ != DockTab::none && !(latest != nullptr && latest->running)) focus_.activate(*dock_->panel());
    }
    dock_->refresh();
    requestFrame();
}

void MainView::refreshPlan(bool animated) {
    plan_ = planWindow(getWidth(), getHeight(), sizes_);
    const int left = plan_.browser > 0 && !plan_.browserFloats ? plan_.browser + kGap : 0, right = plan_.ai > 0 && !plan_.aiFloats ? plan_.ai + kGap : 0;
    left_.set(static_cast<float>(left));
    right_.set(static_cast<float>(right));
    dockTop_.set(static_cast<float>(plan_.dock));
    browserOut_.set(plan_.browser > 0 ? 1.0f : 0.0f);
    aiOut_.set(plan_.ai > 0 ? 1.0f : 0.0f);
    if (!animated || ui.reducedMotion || getWidth() <= 0)
        for (Spring* s : {&left_, &right_, &dockTop_, &browserOut_, &aiOut_}) s->snap(s->target());
    if (!isMoving()) {
        finishMove();
        return;
    }
    laidLeft_ = std::min({laidLeft_, left, static_cast<int>(left_.value())});
    laidRight_ = std::min({laidRight_, right, static_cast<int>(right_.value())});
    laidDock_ = std::max({laidDock_, plan_.dock, static_cast<int>(std::ceil(dockTop_.value()))});
    coveredBelow_ = std::min({coveredBelow_, plan_.dock, static_cast<int>(dockTop_.value())});
    placePanels();
    slidePanels();
    requestFrame();
}

void MainView::finishMove() {
    laidLeft_ = static_cast<int>(left_.target());
    laidRight_ = static_cast<int>(right_.target());
    laidDock_ = coveredBelow_ = plan_.dock;
    if (!sizes_.dockOpen) dock_->show(DockTab::none);
    placePanels();
    slidePanels();
    requestFrame();
}

void MainView::placePanels() {
    const int w = getWidth(), h = getHeight();
    if (w <= 0 || h <= 0) return;
    const int y0 = metrics::topBar + kGap, tall = roomBetweenBars(h), y1 = y0 + tall;
    top_->setBounds(0, 0, w, metrics::topBar);
    status_->setBounds(0, y1, w, metrics::statusBar);

    const int x0 = kGap + laidLeft_, middle = std::max(0, w - kGap - laidRight_ - x0);
    const bool arrangementShows = coveredBelow_ + kGap < tall;
    if (arrangementShows) arrangement_->setBounds(x0, y0, middle, tall - coveredBelow_ - kGap);
    arrangement_->setVisible(arrangementShows);
    dock_->setBounds(x0, y1 - laidDock_, middle, laidDock_);

    if (browser_ != nullptr) {
        browser_->setBounds(kGap, y0, plan_.browser > 0 ? plan_.browser : browser_->getWidth(), tall);
        browser_->setVisible(plan_.browser > 0 || browserOut_.moving());
    }
    if (ai_ != nullptr) {
        const int width = plan_.ai > 0 ? plan_.ai : ai_->getWidth();
        ai_->setBounds(w - kGap - width, y0, width, tall);
        ai_->setVisible(plan_.ai > 0 || aiOut_.moving());
    }
    shade_->setBounds(getLocalBounds());
    shade_->over = {plan_.browserFloats ? browser_.get() : nullptr, plan_.aiFloats ? ai_.get() : nullptr};

    // The handles lie in the gaps. Those of closed panels stay at the edge of the window, to pull the panel out again.
    browserSplit_.setBounds(plan_.browser > 0 ? kGap + plan_.browser : 0, y0, kGap, tall);
    aiSplit_.setBounds(plan_.ai > 0 ? w - 2 * kGap - plan_.ai : w - kGap, y0, kGap, tall);
    // The one of the dock ends where a floating panel begins: it lies above all panels and would take their clicks.
    const int from = plan_.browserFloats ? kGap + plan_.browser : kGap + static_cast<int>(left_.target());
    const int to = plan_.aiFloats ? w - kGap - plan_.ai : w - kGap - static_cast<int>(right_.target());
    dockSplit_.setBounds(from, y1 - plan_.dock - kGap, std::max(0, to - from), kGap);
    dockSplit_.setVisible(!plan_.dockCovers);
}

void MainView::slidePanels() {
    arrangement_->slideX = dock_->slideX = left_ - static_cast<float>(laidLeft_);
    dock_->slideY = static_cast<float>(laidDock_) - dockTop_;
    const auto away = [](const View& v, float out) { return (1.0f - out) * static_cast<float>(v.getWidth() + 2 * kGap); };
    if (browser_ != nullptr) browser_->slideX = -away(*browser_, browserOut_);
    if (ai_ != nullptr) ai_->slideX = away(*ai_, aiOut_);
    // The handles are where they will be; until then they would only lie across a panel.
    for (Divider* d : {&browserSplit_, &aiSplit_, &dockSplit_}) d->away = isMoving();
}

void MainView::makeSplitters() {
    browserSplit_.id = "browser.divider";
    browserSplit_.onBegin = [this] { grabbed_ = static_cast<float>(plan_.browser); };
    browserSplit_.onDrag = [this](float by) { dragSide(true, grabbed_ + by); };
    browserSplit_.onReset = [this] {
        sizes_.browser = static_cast<float>(metrics::browserWidth);
        ui.editor().browserOpen = true;
        ui.editor().notify();
        refreshPlan(true);
        saveLayout();
    };
    aiSplit_.id = "ai_panel.divider";
    aiSplit_.onBegin = [this] { grabbed_ = static_cast<float>(plan_.ai); };
    aiSplit_.onDrag = [this](float by) { dragSide(false, grabbed_ - by); };
    aiSplit_.onReset = [this] {
        sizes_.ai = static_cast<float>(metrics::aiPanelWidth);
        ui.editor().aiPanelOpen = true;
        ui.editor().notify();
        refreshPlan(true);
        saveLayout();
    };
    dockSplit_.id = "dock.divider";
    dockSplit_.onBegin = [this] { grabbed_ = static_cast<float>(plan_.dock); };
    dockSplit_.onDrag = [this](float by) {
        const float height = grabbed_ - by;
        const bool open = height >= kCloseDockBelow;
        if (open) sizes_.dock = std::max(height, limits::dockMin);
        if (open != sizes_.dockOpen) toggleDock();
        sizesDirty_ = true;
        requestFrame();
    };
    dockSplit_.onReset = [this] {
        sizes_.dock = 0.0f;
        if (!sizes_.dockOpen) toggleDock();
        refreshPlan(true);
        saveLayout();
    };
    for (Divider* d : {&browserSplit_, &aiSplit_, &dockSplit_}) d->onEnd = [this] { saveLayout(); };
}

void MainView::dragSide(bool browser, float width) {
    // A panel that is dragged too small closes, and keeps the width it had for the next time.
    const bool open = width >= limits::collapse;
    if (open) (browser ? sizes_.browser : sizes_.ai) = browser ? std::clamp(width, limits::browserMin, limits::browserMax) : std::clamp(width, limits::aiMin, limits::aiMax);
    setOpen(browser ? ui.editor().browserOpen : ui.editor().aiPanelOpen, open);
    sizesDirty_ = true;
    requestFrame();
}

void MainView::resized() {
    refreshPlan(false);
    marks_->setBounds(getLocalBounds());
    overlay_.resize();
    if (big_.content != nullptr) big_.checkAt = ui.now + 0.25;
    requestFrame();
}

void MainView::draw(Canvas& c) { c.rect(area(), theme().window); }

void MainView::tick(double dt) {
    focus_.update();
    if (std::exchange(sizesDirty_, false)) refreshPlan(isMoving());
    if (isMoving()) {
        for (Spring* s : {&left_, &right_, &dockTop_, &browserOut_, &aiOut_}) s->step(dt);
        if (isMoving()) slidePanels();
        else finishMove();
        requestFrame();
    }

    View* active = focus_.active();
    if (active == nullptr || !isShownIn(*active, this)) {       // closed: the keyboard goes to what is still there
        active = arrangement_->isVisible() ? arrangement_.get() : dock_->panel();
        if (active != nullptr) focus_.activate(*active);
    }
    if (active == arrangement_.get() || (active != nullptr && active == dock_->panel())) lastEditor_ = active;
    if (active != nullptr) {
        const View& box = active == dock_->panel() ? static_cast<const View&>(*dock_) : *active;
        float from = 0.0f, to = area().w;
        if (plan_.browserFloats && browser_ != nullptr && active != browser_.get()) from = browser_->areaIn(*this).right() + browser_->slideX;
        if (plan_.aiFloats && ai_ != nullptr && active != ai_.get()) to = ai_->areaIn(*this).x + ai_->slideX;
        marks_->setActive(&box, box.areaIn(*this).moved(box.slideX, box.slideY), {from, 0.0f, std::max(0.0f, to - from), area().h});
    }

    if (pointing_) pointWhenReady();
    aiRest_ = std::max(0.0, aiRest_ - dt);
    if (aiFrames_ > 0) {
        if (aiRest_ <= 0.0) placeAiCursor();
        else requestFrame();
    }
    if (big_.content != nullptr) refitDialog();
    if (!std::exchange(greeted_, true) && getWidth() > 0) greet();
}

// ---------------------------------------------------------------------------------------- panels
View* MainView::panelOf(const juce::Component& c) const {
    View* const editor = dock_ != nullptr ? dock_->panel() : nullptr;
    for (const juce::Component* at = &c; at != nullptr && at != this; at = at->getParentComponent()) {
        for (View* p : {arrangement_.get(), browser_.get(), ai_.get(), editor})
            if (p != nullptr && at == p) return p;
        // The bar of the dock belongs to its editor, except for the tabs and buttons, which act on their own.
        if (at == dock_.get()) return &c == at || dock_->isTool(c) ? editor : nullptr;
    }
    return nullptr;
}

void MainView::openEditor(DockTab tab) {
    View* const now = dock_->panel();
    auto& e = ui.editor();
    if (e.dock == tab && now != nullptr && focus_.active() != now) {
        focus_.activate(*now);
        return;
    }
    e.dock = e.dock == tab ? DockTab::none : tab;
    e.notify();
}

void MainView::toggleDock() {
    auto& e = ui.editor();
    e.dock = e.dock == DockTab::none ? lastTab_ : DockTab::none;
    e.notify();
}

void MainView::toggleFullDock() {
    sizes_.dockFull = !sizes_.dockOpen || !sizes_.dockFull;
    dock_->setFull(sizes_.dockFull);
    if (!sizes_.dockOpen) toggleDock();
    refreshPlan(true);
    saveLayout();
}

void MainView::showArrangement() {
    if (sizes_.dockFull) toggleFullDock();
    if (plan_.dockCovers && sizes_.dockOpen) toggleDock();      // a window so low that only one of them fits
    focus_.activate(*arrangement_);
}

void MainView::setOpen(bool& flag, bool open) {
    if (flag == open) return;
    flag = open;
    ui.editor().notify();
}

void MainView::toggleBrowser() { setOpen(ui.editor().browserOpen, !ui.editor().browserOpen); }
void MainView::toggleAiPanel() { setOpen(ui.editor().aiPanelOpen, !ui.editor().aiPanelOpen); }

// A song that was just opened: its first notes are in the editor, and a keyboard plays their track. The clip itself is
// not selected, so Del has nothing to delete.
void MainView::showFirstClip() {
    auto& e = ui.editor();
    const auto& tracks = ui.project().tracks;
    if (tracks.empty() || ui.project().findTrack(e.track) != nullptr) return;
    const auto hasNotes = [](const auto& t) { return std::any_of(t->clips.begin(), t->clips.end(), [](const auto& c) { return c->type == ClipType::midi; }); };
    const auto found = std::find_if(tracks.begin(), tracks.end(), hasNotes);
    const auto& track = found != tracks.end() ? *found : tracks.front();
    e.track = track->id;
    if (!track->clips.empty()) e.clip = track->clips.front()->id;
    e.notify();
}

void MainView::searchBrowser() {
    setOpen(ui.editor().browserOpen, true);
    if (browser_ != nullptr && !focusFirstText(*browser_)) focus_.activate(*browser_);
}

void MainView::ask(std::vector<std::string> subject, std::string text) {
    setOpen(ui.editor().aiPanelOpen, true);
    if (askPanel_) askPanel_(std::move(subject), std::move(text));
    else if (ai_ != nullptr) focus_.activate(*ai_);
}

void MainView::askAboutSelection() {
    const auto& e = ui.editor();
    std::vector<std::string> subject;
    if (!e.notes.empty() && e.clip) subject.push_back(e.clip.str());
    else if (!e.clips.empty())
        for (const auto id : e.clips) subject.push_back(id.str());
    else
        for (const auto id : e.selectedTracks()) subject.push_back(id.str());
    ask(std::move(subject), {});
}

// ------------------------------------------------------------------------------------------ keys
bool MainView::isTyping() const {
    const auto* text = dynamic_cast<juce::TextInputTarget*>(ui.focused.getComponent());
    return text != nullptr && text->isTextInputActive();
}

// Runs before the view with the focus sees the key. Two things come first wherever the keyboard is: letters that are
// notes, and the answer to a proposal. Everything that is open or going on is first in turn: the text being written,
// the menu, the drag that Esc cancels.
bool MainView::firstLook(const juce::KeyPress& key) {
    const auto* focused = ui.focused.getComponent();
    if (isTyping() || ui.overlay->isModal() || ui.overlay == focused || ui.overlay->isParentOf(focused)) return false;
    if (typing_.keyPressed(key)) return true;
    if (ui.pressed != nullptr || ui.overlay->dragging() != nullptr || ui.session.proposals().pending() == nullptr) return false;
    const Shortcut* s = shortcuts(ui).find(key, scope::everywhere | scope::proposal, typing_.isOn());
    return s != nullptr && (s->scopes & scope::proposal) != 0 && runShortcut(ui, s->id);
}

bool MainView::keyPressed(const juce::KeyPress& key) {
    if (firstLook(key)) return true;
    focus_.update();
    auto* const focused = ui.focused.getComponent();
    if (ui.overlay->isParentOf(focused)) {
        // Keys that an open popup leaves over still play and undo, but they never touch what lies below it.
        const Shortcut* s = shortcuts(ui).find(key, scope::everywhere);
        const bool harmless = s != nullptr && !isTyping() && (s->group == ShortcutGroup::transport || s->group == ShortcutGroup::program || s->id == "edit.undo" || s->id == "edit.redo");
        return harmless && runShortcut(ui, s->id);
    }
    if (!isTyping() && focus_.passKey(key)) return true;
    // Whoever writes to the AI can still answer its proposal with Tab or Esc, once its own panel has no use for the key.
    const bool answers = ai_ != nullptr && ai_->isParentOf(focused) && ui.session.proposals().pending() != nullptr;
    if (runShortcut(ui, key, answers ? scope::everywhere | scope::proposal : scope::everywhere)) return true;
    return key.isKeyCode(juce::KeyPress::tabKey);   // otherwise JUCE moves the focus to some view that wants it
}

bool MainView::keyStateChanged(bool) {
    typing_.keysMoved();
    return typing_.isPlaying();
}

const std::vector<MainView::Action>& MainView::actions() {
    static const std::vector<Action> list = {
        {"song.new", [](MainView& v) { v.files_.newSong(); }},
        {"song.open", [](MainView& v) { v.files_.open(); }},
        {"song.save", [](MainView& v) { v.files_.save(); }},
        {"song.save_as", [](MainView& v) { v.files_.saveAs(); }},
        {"song.export", [](MainView& v) { v.exportSong(); }},
        {"settings.open", [](MainView& v) { v.showSettings({}); }},
        {"shortcuts.open", [](MainView& v) { v.showSettings("shortcuts"); }},
        {"typing_keyboard", [](MainView& v) { v.typing_.setOn(!v.typing_.isOn()); }},
        {"menu.context", [](MainView& v) { v.showContextMenu(); }},
        {"view.fullscreen", [](MainView& v) { v.toggleFullScreen(); }},
        {"view.arrangement", [](MainView& v) { v.showArrangement(); }},
        {"view.piano_roll", [](MainView& v) { v.openEditor(DockTab::pianoRoll); }},
        {"view.step_grid", [](MainView& v) { v.openEditor(DockTab::stepGrid); }},
        {"view.mixer", [](MainView& v) { v.openEditor(DockTab::mixer); }},
        {"view.devices", [](MainView& v) { v.openEditor(DockTab::devices); }},
        {"view.audio_clip", [](MainView& v) { v.openEditor(DockTab::audioClip); }},
        {"view.dock", [](MainView& v) { v.toggleDock(); }},
        {"view.browser", [](MainView& v) { v.toggleBrowser(); }},
        {"view.ai_panel", [](MainView& v) { v.toggleAiPanel(); }},
        {"view.search_browser", [](MainView& v) { v.searchBrowser(); }},
        {"ai.ask", [](MainView& v) { v.askAboutSelection(); }},
        {"ai.accept", [](MainView& v) { v.acceptProposal(); }},
        {"ai.reject", [](MainView& v) { v.rejectProposal(); }},
        {"ui.zoom_in", [](MainView& v) { stepZoom(v.ui, 1); }},
        {"ui.zoom_out", [](MainView& v) { stepZoom(v.ui, -1); }},
        {"ui.zoom_auto", [](MainView& v) { v.ui.session.settings().set("ui.zoom", nullptr); }},
        {"transport.follow", [](MainView& v) { v.changeEditor([](EditorState& e) { e.followPlayhead = !e.followPlayhead; }); }},
        {"grid.snap", [](MainView& v) { v.changeEditor([](EditorState& e) { e.snap = !e.snap; }); }},
        {"grid.triplets", [](MainView& v) { v.changeEditor([](EditorState& e) { e.triplets = !e.triplets; }); }},
        {"grid.adaptive", [](MainView& v) { v.changeEditor([](EditorState& e) { e.grid = 0; }); }},
        {"grid.1", [](MainView& v) { v.changeEditor([](EditorState& e) { e.grid = kTicksPerWhole; }); }},
        {"grid.2", [](MainView& v) { v.changeEditor([](EditorState& e) { e.grid = kTicksPerWhole / 2; }); }},
        {"grid.4", [](MainView& v) { v.changeEditor([](EditorState& e) { e.grid = kTicksPerWhole / 4; }); }},
        {"grid.8", [](MainView& v) { v.changeEditor([](EditorState& e) { e.grid = kTicksPerWhole / 8; }); }},
        {"grid.16", [](MainView& v) { v.changeEditor([](EditorState& e) { e.grid = kTicksPerWhole / 16; }); }},
        {"grid.32", [](MainView& v) { v.changeEditor([](EditorState& e) { e.grid = kTicksPerWhole / 32; }); }},
        {"grid.64", [](MainView& v) { v.changeEditor([](EditorState& e) { e.grid = kTicksPerWhole / 64; }); }},
    };
    return list;
}

std::function<void()> MainView::actionFor(const std::string& wanted) {
    const auto& own = actions();
    if (const auto it = std::find_if(own.begin(), own.end(), [&](const Action& a) { return wanted == a.id; }); it != own.end()) {
        if ((wanted == "ai.accept" || wanted == "ai.reject") && ui.session.proposals().pending() == nullptr) return {};
        return [this, run = it->run] { run(*this); };
    }
    // The panel that was used last, then the bars, which never have the keyboard. An editor also answers for the
    // browser and the AI panel, but not where a key could mean something that lies in those: Del, copy, rename.
    const auto askUpwards = [&](View* from) -> std::function<void()> {
        for (juce::Component* c = from; c != nullptr && c != this; c = c->getParentComponent())
            if (auto* target = dynamic_cast<ShortcutTarget*>(c))
                if (auto action = target->actionFor(wanted)) return action;
        return {};
    };
    if (auto action = askUpwards(focus_.receiver())) return action;
    for (View* bar : {top_.get(), status_.get()})
        if (auto action = askUpwards(bar)) return action;
    if (const Shortcut* s = shortcuts(ui).byId(wanted); s != nullptr && (s->group != ShortcutGroup::edit || (s->scopes & scope::everywhere) == 0) && lastEditor_ != nullptr && lastEditor_ != focus_.active())
        return askUpwards(lastEditor_);
    return {};
}

void MainView::changeEditor(void (*change)(EditorState&)) {
    change(ui.editor());
    ui.editor().notify();
}

void MainView::acceptProposal() {
    if (const Proposal* p = ui.session.proposals().pending()) ui.run("proposal_accept", {{"id", p->id}});
}

void MainView::rejectProposal() {
    const Proposal* p = ui.session.proposals().pending();
    if (p == nullptr) return;
    const std::string id = p->id;
    if (!ui.run("proposal_reject", {{"id", id}})) return;
    ui.overlay->toast(ui.tr("Proposal rejected", "已放弃建议"), Overlay::Tone::info, ui.tr("Restore", "恢复"), [this, id] {
        auto& store = ui.session.proposals();
        Proposal* const back = store.find(id);      // gone when another song was opened
        if (back == nullptr || back->state != Proposal::State::rejected) return;
        back->state = Proposal::State::ready;
        store.touched(*back);
    });
}

void MainView::showContextMenu() {
    // For what is selected, next to it. Panels that have more to offer handle the shortcut themselves.
    View* const panel = focus_.active();
    if (panel == nullptr) return;
    const auto& e = ui.editor();
    const Project& song = ui.project();
    Place place;
    std::vector<MenuItem> items;
    if (panel == dock_->panel(DockTab::devices) && song.findDevice(e.device) != nullptr) {
        place.device = e.device;
        items = deviceMenu(ui, e.device);
    } else if (panel != dock_->panel(DockTab::mixer) && !e.clips.empty() && song.findClip(e.clips.back()) != nullptr) {
        place.clip = e.clips.back();
        items = clipMenu(ui, place.clip);
    } else if (song.findTrack(e.track) != nullptr) {
        place.track = e.track;
        items = trackMenu(ui, e.track);
    } else {
        items = addTrackMenu(ui);
    }
    const RectF whole = panel->areaIn(*this);
    const RectF at = find(*panel, place, true).value_or(RectF{whole.x + 24.0f, whole.y + 24.0f, 0.0f, 0.0f});
    ui.overlay->showContextMenu(std::move(items), *this, at.x + std::min(at.w * 0.5f, 60.0f), at.y + std::min(at.h * 0.5f, 24.0f));
}

void MainView::exportSong() { showExportDialog(ui); }

void MainView::offerPalette(PaletteOffer& offer) {
    offer.askAi = [this](const std::string& sentence) { ask({}, sentence); };
    const auto add = [&](std::string id, Caption title, Caption note, std::string icon, std::string words, std::function<void()> run) {
        PaletteItem item;
        item.id = std::move(id);
        item.title = std::move(title);
        item.note = std::move(note);
        item.icon = std::move(icon);
        item.words = std::move(words);
        item.run = [run = std::move(run)](const Json&) {
            run();
            return true;
        };
        offer.items.push_back(std::move(item));
    };
    add("window:import", {"Import audio or MIDI", "导入音频或 MIDI"}, {"Song", "歌曲"}, "download-simple", "wav mp3 mid 采样", [this] { files_.importFiles(); });
    add("window:welcome", {"Welcome page", "欢迎页"}, {"Program", "程序"}, "bitlody-note", "demo tips start 演示 入门 教程", [this] { showWelcome(); });
    struct Page { const char *id, *en, *zh, *icon, *words; };
    for (const Page& p : {Page{"audio", "Audio settings", "音频设置", "speaker-high", "device asio wasapi output buffer 声卡 设备 延迟"}, Page{"midi", "MIDI settings", "MIDI 设置", "piano-keys", "keyboard controller input 键盘 控制器"},
                          Page{"plugins", "Plug-in settings", "插件设置", "plugs", "vst3 au scan folder 扫描 文件夹"}, Page{"appearance", "Appearance", "外观设置", "palette", "theme language zoom 主题 语言 缩放"},
                          Page{"ai", "AI connection", "AI 连接", "robot", "mcp server claude codex gemini cursor token 服务"}, Page{"about", "About Bitlody", "关于 Bitlody", "info", "version licence 版本 许可"}})
        add(std::string("settings:") + p.id, {p.en, p.zh}, {"Settings", "设置"}, p.icon, p.words, [this, page = std::string(p.id)] { showSettings(page); });
    for (const auto& file : ui.session.recentSongs()) {
        if (file == ui.session.songFile()) continue;
        add("recent:" + fromJuce(file.getFullPathName()), Caption(fromJuce(file.getFileNameWithoutExtension())), {"Recent song", "最近的歌曲"}, "vinyl-record", "open 打开", [this, file] { files_.open(file); });
    }
}

// --------------------------------------------------------------------------------------- dialogs
void MainView::openBig(std::string title, std::unique_ptr<View> content, std::vector<DialogButton> buttons, std::function<void()> again, DialogSize (*size)(int, int)) {
    const DialogSize s = size(getWidth(), getHeight());
    content->setSize(s.width, s.height);
    big_ = {content.get(), std::move(again), size, 0.0, ui.chinese};
    ui.overlay->showDialog(std::move(title), std::move(content), std::move(buttons));
}

// A dialog cannot change its size nor the language of its title and buttons. When the window, the zoom or the language
// is another one, it is opened anew.
void MainView::refitDialog() {
    if (big_.chinese == ui.chinese) {
        if (big_.checkAt <= 0.0) return;
        if (ui.now < big_.checkAt) {                // still being dragged
            requestFrame();
            return;
        }
        big_.checkAt = 0.0;
        const DialogSize s = big_.size(getWidth(), getHeight());
        if (big_.content->getWidth() == s.width && big_.content->getHeight() == s.height) return;
    }
    big_.chinese = ui.chinese;
    juce::MessageManager::callAsync([self = juce::Component::SafePointer<MainView>(this), content = big_.content, again = big_.again] {
        if (self == nullptr || content == nullptr || !isShownIn(*content, self)) return;
        // With whatever is open above it: a menu, a question.
        for (int i = 0; i < 8 && content != nullptr && isShownIn(*content, self); ++i) self->ui.overlay->close();
        again();
    });
}

void MainView::showSettings(const std::string& page) {
    if (auto* open = dynamic_cast<SettingsView*>(big_.content.getComponent()); open != nullptr && isShownIn(*open, this)) {
        open->showPage(page);
        return;
    }
    std::vector<DialogButton> buttons;
    buttons.push_back({ui.tr("Done", "完成"), DialogButton::Role::primary, {}});
    openBig(ui.tr("Settings", "设置"), createSettings(ui, page), std::move(buttons), [this] { showSettings({}); }, settingsSize);
}

void MainView::showWelcome() {
    ui.session.settings().set("welcomed", true);
    std::vector<DialogButton> buttons;
    buttons.push_back({ui.tr("Start making music", "开始做音乐"), DialogButton::Role::primary, {}});
    openBig(ui.tr("Welcome to Bitlody", "欢迎使用 Bitlody"), createWelcome(ui), std::move(buttons), [this] { showWelcome(); }, welcomeSize);
}

void MainView::greet() {
    // Settings that are only in memory belong to a test or a picture, not to somebody who starts for the first time.
    if (ui.session.options().settingsDir == juce::File() || ui.session.settings().get("welcomed", false)) return;
    juce::MessageManager::callAsync([self = juce::Component::SafePointer<MainView>(this)] {
        if (self != nullptr && !self->ui.overlay->isModal()) self->showWelcome();
    });
}

// ----------------------------------------------------------------------------------------- drops
bool MainView::canDrop(const DragItem& item, float, float) {
    const DragContent content = contentOf(item);
    const bool song = content == DragContent::song;
    // Devices are left to the panels: on a bar they would only be there by accident.
    if (!song && !((content == DragContent::audio || content == DragContent::midi) && canDropAsNewTrack(ui, item))) return false;
    marks_->showDrop(song ? "vinyl-record" : content == DragContent::midi ? "piano-keys" : "waveform", song ? ui.tr("Release to open the song", "松开以打开歌曲") : ui.tr("Release to add it as a new track", "松开以作为新轨道加入"));
    return true;
}

void MainView::drop(const DragItem& item, float, float) {
    marks_->hideDrop();
    if (contentOf(item) == DragContent::song) {
        const auto path = item.data.find("path");
        if (path != item.data.end() && path->is_string()) files_.open(juce::File(toJuce(path->get<std::string>())));
        return;
    }
    dropAsNewTrack(ui, item, {}, static_cast<Tick>(std::llround(std::max(0.0, ui.engine().transport().tick))));
}

// -------------------------------------------------------------------------------------- pointing
std::optional<RectF> MainView::find(View& panel, const Place& place, bool scrollThere) {
    if (!isShownIn(panel, this)) return std::nullopt;
    const RectF whole = panel.areaIn(*this);
    if (auto* locator = dynamic_cast<Locator*>(&panel)) {
        const auto r = locator->locate(place.track, place.clip, place.device, scrollThere);
        if (!r) return std::nullopt;
        const RectF seen = r->moved(whole.x, whole.y).intersect(whole);
        return seen.empty() ? std::nullopt : std::optional<RectF>(seen);
    }
    // Panels that say nothing still name their controls after the objects.
    const std::string object = place.device ? place.device.str() : place.clip ? place.clip.str() : place.track ? place.track.str() : std::string();
    if (object.empty()) return std::nullopt;
    const View* v = findSpeaking(panel, object);
    if (v == nullptr) return std::nullopt;
    const RectF seen = v->areaIn(*this).intersect(whole);
    return seen.empty() ? std::nullopt : std::optional<RectF>(seen);
}

std::optional<RectF> MainView::findVisible(const Place& place) {
    // The notes of a clip are in its editor when that is open; everything else is where it is in the song.
    std::vector<View*> panels = {arrangement_.get(), dock_->panel()};
    if (place.device || (place.clip && place.clip == ui.editor().clip)) std::swap(panels[0], panels[1]);
    for (View* p : panels)
        if (p != nullptr)
            if (const auto r = find(*p, place, false)) return r;
    return std::nullopt;
}

void MainView::reveal(TrackId track, ClipId clip, DeviceId device) {
    const Project& song = ui.project();
    const Track* owner = nullptr;
    if (device) song.findDevice(device, &owner);
    else if (clip) song.findClip(clip, &owner);
    if (owner != nullptr) track = owner->id;
    if (song.findTrack(track) == nullptr) return;
    auto& e = ui.editor();
    if (device) {
        e.track = track;
        e.device = device;
        e.dock = DockTab::devices;
        e.notify();
    } else if (plan_.dockCovers) {
        if (sizes_.dockFull) toggleFullDock();
        else toggleDock();
    }
    // Panels follow the selection when the next frame is made, so the place is asked for from then on.
    pointing_ = Pointing{{track, clip, device}, true, 20};
    requestFrame();
}

void MainView::pointWhenReady() {
    View* const panel = pointing_->place.device ? dock_->panel() : arrangement_.get();
    requestFrame();
    if (panel == nullptr || isMoving()) return;
    auto at = find(*panel, pointing_->place, pointing_->scroll);
    pointing_->scroll = false;                      // once is enough
    if (!at && --pointing_->framesLeft > 0) return;
    marks_->point(at.value_or(panel->areaIn(*this).inset(4.0f)), theme().accent);
    pointing_.reset();
}

void MainView::followAi(const Activity& a) {
    auto* const cursor = ui.overlay->aiCursor();
    if (cursor == nullptr) return;
    if (a.clip || a.device || a.track) {
        const Command* c = ui.session.commands().find(a.command);
        aiPlace_ = {a.track, a.clip, a.device};
        aiLabel_ = a.client + " · " + (c != nullptr ? ui.tr(c->title, c->titleZh) : a.title);
        aiFrames_ = 4;                              // what it has just added is on the screen in the next frame
        requestFrame();
    }
    aiBusy_ = a.running;
    if (!a.running && aiFrames_ == 0) cursor->idle();
}

void MainView::placeAiCursor() {
    auto* const cursor = ui.overlay->aiCursor();
    if (cursor == nullptr) return;
    const auto at = findVisible(aiPlace_);
    if (at) {
        cursor->moveTo(*at, aiLabel_);
        aiRest_ = 0.35;                             // an AI can make many changes in a second: then only the newest place counts
    }
    aiFrames_ = at ? 0 : aiFrames_ - 1;
    if (aiFrames_ == 0 && !aiBusy_) cursor->idle();
    requestFrame();
}

}  // namespace bitlody::ui
