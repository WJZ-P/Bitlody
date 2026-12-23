#include "ui/main/Dock.h"

#include "ui/controls/Paint.h"
#include "ui/overlay/Shortcuts.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {

constexpr int kBar = metrics::dockTabs, kTabHeight = 26, kEdge = 8, kSmallButton = 24;
constexpr int kToolsWish = 280, kToolsLeast = 60;       // room for the tools of a panel before the tabs lose their names

std::unique_ptr<View> create(DockTab tab, UiContext& ui) {
    switch (tab) {
        case DockTab::pianoRoll: return createPianoRoll(ui);
        case DockTab::stepGrid: return createStepGrid(ui);
        case DockTab::mixer: return createMixer(ui);
        case DockTab::devices: return createDeviceChain(ui);
        case DockTab::audioClip: return createAudioEditor(ui);
        case DockTab::none: break;
    }
    return nullptr;
}

// The tabs of Choice.h, which here can also be all "off": while the dock is closed the last one used only keeps its
// colour, and a click on it opens the dock again.
class DockTabs final : public Tabs {
public:
    using Tabs::Tabs;
    std::function<void(int index)> onAgain;
    std::function<void()> onDouble;
    void setActive(bool active) {
        active_.set(active ? 1.0f : 0.0f);
        requestFrame();
    }

    void mouseDown(const juce::MouseEvent& e) override {
        const int before = index();
        const bool same = !e.mods.isPopupMenu() && itemArea(before).contains(mouseX(e), mouseY(e));
        Tabs::mouseDown(e);
        if (same) fire(onAgain, before);
    }
    void mouseDoubleClick(const juce::MouseEvent&) override { fire(onDouble); }
    void tick(double dt) override {
        Tabs::tick(dt);
        animate(active_, dt);
    }
    void draw(Canvas& c) override {
        const Overdraw room(c, area());
        const RectF m{marker().x, 0.0f, marker().w, area().h};
        const float radius = paint::radius(theme(), m.h), h = glow(index());
        for (int i = 0; i < count(); ++i)
            if (const float g = glow(i) * (i == index() ? 1.0f - active_ : 1.0f - closeness(i)); g > 0.01f) c.box(itemArea(i), theme().raised.withAlpha(0.5f * g), radius);
        if (active_ > 0.01f) {
            const gfx::ScopedAlpha there(c, active_);
            const RectF face = paint::raised(c, theme(), m, paint::face(theme(), theme().raised, 0.0f, h, press() * 0.6f), radius, h * 0.5f, press() * 0.5f, isSliding());
            drawRipple(c, face, radius, theme().text);
        }
        drawFocus(c, m, radius);
        for (int i = 0; i < count(); ++i) drawItem(c, i, itemArea(i), active_ > 0.5f && closeness(i) > 0.5f ? fonts::strong : fonts::body, 14.0f);
    }

private:
    Spring active_{1.0f, 0.12f};
};

}  // namespace

const std::vector<Dock::Entry>& Dock::entries() {
    static const std::vector<Entry> list = {
        {DockTab::pianoRoll, "piano-roll", {"Piano roll", "钢琴卷帘"}, {"The notes of the selected clip", "编辑所选片段的音符"}, "view.piano_roll"},
        {DockTab::stepGrid, "grid-four", {"Steps", "步进格"}, {"Beats as a grid of steps", "用步进格编排节奏"}, "view.step_grid"},
        {DockTab::mixer, "faders", {"Mixer", "混音台"}, {"Volume, pan and sends of all tracks", "所有轨道的音量、声像和发送"}, "view.mixer"},
        {DockTab::devices, "plugs-connected", {"Devices", "设备链"}, {"Instrument and effects of the selected track", "所选轨道的乐器和效果"}, "view.devices"},
        {DockTab::audioClip, "waveform", {"Audio", "音频"}, {"The recording in the selected clip", "编辑所选的音频片段"}, "view.audio_clip"},
    };
    return list;
}

Dock::Dock(UiContext& context)
    : View(context), full_(context, "arrows-out-simple", {}, Button::Look::flat), open_(context, "caret-down", {}, Button::Look::flat), probe_(context, {}), proposal_(context), chinese_(context.chinese) {
    id = "dock";
    auto tabs = std::make_unique<DockTabs>(ui, items());
    tabs->id = "dock.tabs";
    tabs->focusable = false;
    tabs->onChange = [this](int i) { if (onSelect) onSelect(entries()[static_cast<std::size_t>(i)].tab); };
    tabs->onAgain = [this](int i) { if (shown_ == DockTab::none && onSelect) onSelect(entries()[static_cast<std::size_t>(i)].tab); };
    tabs->onDouble = [this] { if (onToggleFull) onToggleFull(); };
    tabs->onMenu = [this](float x, float y) { menu(x + static_cast<float>(tabs_->getX()), y + static_cast<float>(tabs_->getY())); };
    tabs_ = std::move(tabs);
    full_.id = "dock.full";
    full_.onClick = [this] { if (onToggleFull) onToggleFull(); };
    open_.id = "dock.open";
    open_.onClick = [this] { if (onToggleOpen) onToggleOpen(); };
    for (Button* b : {static_cast<Button*>(&full_), static_cast<Button*>(&open_)}) {
        b->focusable = false;
        b->iconTint = &Theme::textFaint;
    }
    for (View* v : {static_cast<View*>(tabs_.get()), static_cast<View*>(&full_), static_cast<View*>(&open_), static_cast<View*>(&proposal_)}) addChildComponent(*v);
    for (View* v : {static_cast<View*>(tabs_.get()), static_cast<View*>(&full_), static_cast<View*>(&open_)}) v->setVisible(true);
    setFull(false);
}

std::vector<Tabs::Item> Dock::items() const {
    std::vector<Tabs::Item> out;
    for (const auto& e : entries()) {
        Tabs::Item item;
        item.id = toString(e.tab);
        item.icon = e.icon;
        item.text = e.name;
        item.tip = {shortcuts(ui).tip(e.tip.en, e.shortcut), shortcuts(ui).tip(e.tip.zh, e.shortcut)};
        item.badge = badges_[static_cast<std::size_t>(e.tab)];
        out.push_back(std::move(item));
    }
    return out;
}

std::string Dock::badgeOf(DockTab tab) const {
    const Project& song = ui.project();
    if (tab == DockTab::devices) {
        const Track* track = song.findTrack(ui.editor().track);
        return track == nullptr || track->devices.empty() ? std::string() : std::to_string(track->devices.size());
    }
    // The usual answer to "why do I hear nothing?"
    if (tab == DockTab::mixer && std::any_of(song.tracks.begin(), song.tracks.end(), [](const auto& t) { return t->solo; })) return "S";
    return {};
}

void Dock::refresh() {
    bool changed = false;
    for (const auto& e : entries()) {
        auto& badge = badges_[static_cast<std::size_t>(e.tab)];
        if (auto now = badgeOf(e.tab); now != badge) {
            badge = std::move(now);
            changed = true;
        }
    }
    if (changed) layOutBar();
}

View* Dock::panel() const { return shown_ == DockTab::none ? nullptr : panel(shown_); }

View* Dock::need(DockTab tab) {
    auto& slot = panels_[static_cast<std::size_t>(tab)];
    if (tab != DockTab::none && !slot) {
        slot = create(tab, ui);
        if (slot) addChildComponent(*slot);
        if (auto* tools = dynamic_cast<DockTools*>(slot.get()); tools != nullptr && tools->dockTools() != nullptr) {
            addChildComponent(*tools->dockTools());
            // Between its buttons the bar stays the bar: double click and menu work there too.
            tools->dockTools()->setInterceptsMouseClicks(false, true);
        }
    }
    return slot.get();
}

void Dock::show(DockTab tab) {
    if (tab == shown_ && (tab == DockTab::none || panel(tab) != nullptr)) return;
    const bool wasOpen = shown_ != DockTab::none;
    shown_ = tab;
    need(tab);
    for (const auto& e : entries()) {
        View* const p = panel(e.tab);
        if (p == nullptr) continue;
        // Placed before it is shown, so that it never lays itself out for a size it had long ago.
        if (e.tab == tab) p->setBounds(getLocalBounds().withTrimmedTop(kBar));
        p->setVisible(e.tab == tab);
        if (auto* tools = dynamic_cast<DockTools*>(p); tools != nullptr && tools->dockTools() != nullptr) tools->dockTools()->setVisible(e.tab == tab);
    }
    auto* tools = dynamic_cast<DockTools*>(panel());
    tools_ = tools != nullptr ? tools->dockTools() : nullptr;
    if (tab != DockTab::none) {
        marked_ = tab;
        // The new panel works at once; only its picture is uncovered from left to right.
        if (wasOpen && !ui.reducedMotion) wipe_.restart();
    }
    static_cast<DockTabs&>(*tabs_).setActive(tab != DockTab::none);
    open_.setIcon(tab == DockTab::none ? "caret-up" : "caret-down");
    open_.setTip({shortcuts(ui).tip(tab == DockTab::none ? "Open the editors" : "Close the editors", "view.dock"), shortcuts(ui).tip(tab == DockTab::none ? "打开编辑面板" : "收起编辑面板", "view.dock")});
    layOutBar();
    requestFrame();
}

void Dock::setFull(bool full) {
    isFull_ = full;
    full_.setIcon(full ? "arrows-in-simple" : "arrows-out-simple");
    full_.setTip(full ? Caption{"Show the arrangement again · Double click on the bar does the same", "恢复编曲区 · 双击标签栏也可以"} : Caption{"Use the whole height · Double click on the bar does the same", "占满整个高度 · 双击标签栏也可以"});
}

// What is there first when it gets narrow: the buttons of a proposal without its text, then the tabs without the names
// of those that are not showing, then the tabs without any.
void Dock::layOutBar() {
    if (getWidth() <= 0) return;
    int right = getWidth() - kEdge;
    for (Button* b : {static_cast<Button*>(&open_), static_cast<Button*>(&full_)}) {
        right -= kSmallButton;
        b->setBounds(right, (kBar - kSmallButton) / 2, kSmallButton, kSmallButton);
        right -= 2;
    }
    right -= 4;
    const int room = right - kEdge, toolsWish = tools_ != nullptr ? kToolsWish : 0;
    auto list = items();
    const auto offer = [&] {
        probe_.setItems(list);
        return probe_.idealWidth();
    };
    int tabs = offer(), pill = proposal_.wanted() ? proposal_.idealWidth() + kEdge : 0;
    if (tabs + toolsWish + pill > room && pill > 0) pill = proposal_.leastWidth() + kEdge;
    if (tabs + toolsWish + pill > room) {
        for (std::size_t i = 0; i < list.size(); ++i)
            if (entries()[i].tab != marked_) list[i].text = {};
        tabs = offer();
    }
    if (tabs + pill > room) {
        for (auto& item : list) item.text = {};
        tabs = offer();
    }
    tabs = std::min(tabs, std::max(0, room - pill));
    // New items make the marker jump, so only when something about them is new.
    const auto same = [](const Tabs::Item& a, const Tabs::Item& b) { return a.text == b.text && a.tip == b.tip && a.badge == b.badge; };
    if (!std::equal(list.begin(), list.end(), tabs_->items().begin(), tabs_->items().end(), same)) tabs_->setItems(list);
    for (std::size_t i = 0; i < entries().size(); ++i)
        if (entries()[i].tab == marked_) tabs_->setIndex(static_cast<int>(i));
    tabs_->setBounds(kEdge, (kBar - kTabHeight) / 2, tabs, kTabHeight);
    if (proposal_.wanted()) proposal_.setBounds(right - pill + kEdge, (kBar - ProposalBar::kHeight) / 2, pill - kEdge, ProposalBar::kHeight);
    if (tools_ != nullptr) {
        const int x = kEdge + tabs + 12, w = right - pill - x;
        tools_->setVisible(w >= kToolsLeast);
        tools_->setBounds(x, 0, std::max(0, w), kBar);
    }
}

RectF Dock::content() const { return {0.0f, static_cast<float>(kBar), area().w, std::max(0.0f, area().h - static_cast<float>(kBar))}; }

void Dock::resized() {
    layOutBar();
    if (View* p = panel()) p->setBounds(getLocalBounds().withTrimmedTop(kBar));
}

void Dock::tick(double dt) {
    if (chinese_ != ui.chinese) {
        chinese_ = ui.chinese;
        layOutBar();
    }
    if (wipe_.step(dt)) requestFrame();
}

void Dock::draw(Canvas& c) { c.box(area(), theme().panel, theme().panelRadius); }

void Dock::drawOver(Canvas& c) {
    if (!wipe_.done()) c.wipe(content().inset(1.0f), wipe_.easeOut(), theme().panel);
}

void Dock::mouseDown(const juce::MouseEvent& e) {
    Control::finishTyping(ui);
    if (mouseY(e) >= static_cast<float>(kBar)) return;
    if (e.mods.isPopupMenu()) menu(mouseX(e), mouseY(e));
    else if (shown_ == DockTab::none && onSelect) onSelect(marked_);
}

void Dock::mouseDoubleClick(const juce::MouseEvent& e) {
    if (mouseY(e) < static_cast<float>(kBar) && !e.mods.isPopupMenu() && onToggleFull) onToggleFull();
}

void Dock::menu(float x, float y) {
    if (ui.overlay == nullptr) return;
    std::vector<MenuItem> list;
    for (const auto& e : entries()) {
        auto one = shortcutItem(ui, e.shortcut, e.icon);
        one.text = e.name.in(ui);                   // as on the tab
        one.checked = shown_ == e.tab;
        list.push_back(std::move(one));
    }
    list.push_back(MenuItem::line());
    list.push_back(item(isFull_ ? ui.tr("Show the arrangement again", "恢复编曲区") : ui.tr("Use the whole height", "占满整个高度"), isFull_ ? "arrows-in-simple" : "arrows-out-simple", [this] { if (onToggleFull) onToggleFull(); }));
    list.push_back(shortcutItem(ui, "view.dock", shown_ == DockTab::none ? "caret-up" : "caret-down"));
    ui.overlay->showContextMenu(std::move(list), *this, x, y);
}

}  // namespace bitlody::ui
