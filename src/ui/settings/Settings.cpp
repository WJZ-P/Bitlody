#include "ui/settings/Settings.h"

#include "ui/Panels.h"
#include "ui/controls/Paint.h"
#include "ui/settings/Pages.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {

constexpr const char* kLastPage = "settings.page";
constexpr int kListWidth = 158, kGap = 18;

// The list of pages. The marker slides to the page that is showing.
class PageList final : public Control {
public:
    explicit PageList(UiContext& context) : Control(context), glow_(settingsPages().size(), Spring(0.0f, 0.09f)) { id = "settings.pages"; }

    std::function<void(int index)> onChange;
    void setIndex(int index) {
        index_ = index;
        requestFrame();
    }

    void draw(Canvas& c) override {
        const Theme& t = theme();
        const Overdraw room(c, area());
        const auto& pages = settingsPages();
        const float radius = paint::radius(t, rowHeight());
        for (std::size_t i = 0; i < pages.size(); ++i)
            if (glow_[i] > 0.01f && static_cast<int>(i) != index_) c.box(rowArea(static_cast<int>(i)), t.raised.withAlpha(0.45f * glow_[i]), radius);
        const RectF marker{0.0f, y_, area().w, rowHeight()};
        const RectF face = paint::raised(c, t, marker, paint::face(t, t.raised, 0.0f, 0.0f, press() * 0.6f), radius, 0.0f, press() * 0.4f, y_.moving());
        drawRipple(c, face, radius, t.text);
        drawFocus(c, marker, radius);
        for (std::size_t i = 0; i < pages.size(); ++i) {
            const RectF r = rowArea(static_cast<int>(i));
            const float on = std::clamp(1.0f - std::abs(y_ - r.y) / rowHeight(), 0.0f, 1.0f);
            c.icon(pages[i].icon, r.x + 11.0f, r.cy() - 8.0f, 16.0f, t.textDim.mix(t.accent, on));
            c.textIn(on > 0.5f ? fonts::strong : fonts::body, {r.x + 36.0f, r.y, r.w - 42.0f, r.h}, pages[i].title.in(ui), t.textDim.mix(t.text, std::max(on, glow_[i].value())));
        }
    }
    void tick(double dt) override {
        Control::tick(dt);
        y_.set(rowArea(index_).y);
        if (!std::exchange(placed_, true)) y_.snap(y_.target());
        animate(y_, dt);
        for (std::size_t i = 0; i < glow_.size(); ++i) {
            glow_[i].set(isHovered() && static_cast<int>(i) == over_ ? 1.0f : 0.0f);
            animate(glow_[i], dt);
        }
    }
    void mouseMove(const juce::MouseEvent& e) override {
        if (const int now = at(mouseY(e)); now != over_) {
            over_ = now;
            requestFrame();
        }
    }
    void mouseDown(const juce::MouseEvent& e) override {
        if (!acceptPress(e)) return;
        if (const int row = at(mouseY(e)); row >= 0) {
            choose(row);
            sink(mouseX(e), rowArea(row).cy());
        }
    }
    void mouseUp(const juce::MouseEvent&) override { rise(); }
    bool keyPressed(const juce::KeyPress& key) override {
        const int step = key.isKeyCode(juce::KeyPress::downKey) ? 1 : key.isKeyCode(juce::KeyPress::upKey) ? -1 : 0;
        if (step == 0) return Control::keyPressed(key);
        choose(std::clamp(index_ + step, 0, static_cast<int>(glow_.size()) - 1));
        return true;
    }

private:
    // Lower when the window is, so that the last page is always in reach.
    float pitch() const { return std::clamp(area().h / static_cast<float>(glow_.size()), 24.0f, 35.0f); }
    float rowHeight() const { return pitch() - 3.0f; }
    RectF rowArea(int i) const { return {0.0f, static_cast<float>(i) * pitch(), area().w, rowHeight()}; }
    int at(float y) const {
        const int i = static_cast<int>(y / pitch());
        return i >= 0 && i < static_cast<int>(glow_.size()) && y >= 0.0f ? i : -1;
    }
    void choose(int index) {
        if (index == index_) return;
        setIndex(index);
        fire(onChange, index);
    }
    int index_ = 0, over_ = -1;
    std::vector<Spring> glow_;
    Spring y_{0.0f, 0.18f, 0.82f};
    bool placed_ = false;
};

class Settings final : public SettingsView {
public:
    Settings(UiContext& context, const std::string& page) : SettingsView(context), list_(context), pages_(settingsPages().size()) {
        id = "settings";
        getProperties().set("noFirstText", true);       // a stray key must not change a setting
        list_.onChange = [this](int i) { show(i); };
        addAndMakeVisible(list_);
        const std::string wanted = page.empty() ? ui.session.settings().get<std::string>(kLastPage, "audio") : page;
        show(std::max(0, indexOf(wanted)));
        wipe_.finish();
    }
    ~Settings() override {
        if (View* p = pages_[static_cast<std::size_t>(index_)].get()) static_cast<Page*>(p)->shown(false);
    }

    void showPage(const std::string& page) override {
        if (const int i = indexOf(page); i >= 0) show(i);
    }
    std::string page() const override { return settingsPages()[static_cast<std::size_t>(index_)].id; }

    void resized() override {
        const int list = getWidth() < 640 ? 132 : kListWidth;
        list_.setBounds(0, 2, list, getHeight() - 2);
        pageArea_ = {list + kGap, 0, std::max(0, getWidth() - list - kGap), getHeight()};
        for (auto& p : pages_)
            if (p != nullptr) p->setBounds(pageArea_);
    }
    void tick(double dt) override {
        if (wipe_.step(dt)) requestFrame();
    }
    void draw(Canvas& c) override { c.rect({static_cast<float>(pageArea_.getX() - kGap / 2), 0.0f, c.hairline(), area().h}, theme().line.withAlpha(0.7f)); }
    void drawOver(Canvas& c) override {
        const auto& p = pageArea_;
        if (!wipe_.done()) c.wipe({static_cast<float>(p.getX()), static_cast<float>(p.getY()), static_cast<float>(p.getWidth()), static_cast<float>(p.getHeight())}, wipe_.easeOut(), theme().popup);
    }

private:
    static int indexOf(const std::string& page) {
        const auto& all = settingsPages();
        const auto it = std::find_if(all.begin(), all.end(), [&](const PageInfo& p) { return p.id == page; });
        return it == all.end() ? -1 : static_cast<int>(it - all.begin());
    }
    void show(int index) {
        auto& next = pages_[static_cast<std::size_t>(index)];
        if (next != nullptr && next->isVisible() && index == index_) return;
        if (auto& old = pages_[static_cast<std::size_t>(index_)]; old != nullptr) {
            old->setVisible(false);
            old->shown(false);
        }
        index_ = index;
        list_.setIndex(index);
        if (next == nullptr) {
            next = settingsPages()[static_cast<std::size_t>(index)].create(ui);
            next->id = "settings." + page();
            next->setBounds(pageArea_);
            addChildComponent(*next);
        }
        next->refresh();
        next->setVisible(true);
        next->shown(true);
        ui.session.settings().set(kLastPage, page());
        if (!ui.reducedMotion) wipe_.restart();
        requestFrame();
    }

    PageList list_;
    std::vector<std::unique_ptr<Page>> pages_;
    int index_ = 0;
    juce::Rectangle<int> pageArea_;
    Progress wipe_{0.16f};
};

}  // namespace

const std::vector<PageInfo>& settingsPages() {
    static const std::vector<PageInfo> pages = {
        {"audio", "speaker-high", {"Audio", "音频"}, createAudioPage},
        {"midi", "piano-keys", {"MIDI", "MIDI"}, createMidiPage},
        {"plugins", "plugs", {"Plug-ins", "插件"}, createPluginsPage},
        {"appearance", "palette", {"Appearance", "外观"}, createAppearancePage},
        {"ai", "robot", {"AI", "AI"}, createAiPage},
        {"shortcuts", "keyboard", {"Shortcuts", "快捷键"}, createShortcutsPage},
        {"about", "info", {"About", "关于"}, createAboutPage},
    };
    return pages;
}

std::unique_ptr<View> createSettings(UiContext& ui, const std::string& page) { return std::make_unique<Settings>(ui, page); }

DialogSize settingsSize(int w, int h) noexcept { return {std::clamp(w - 120, 500, 860), std::clamp(h - 170, 200, 580)}; }
DialogSize welcomeSize(int w, int h) noexcept { return {std::clamp(w - 120, 500, 860), std::clamp(h - 170, 200, 620)}; }

void stepZoom(UiContext& ui, int steps) {
    const float now = ui.session.settings().get("ui.zoom", 1.0f) * 100.0f;
    const auto nearest = std::min_element(kZoomPercents.begin(), kZoomPercents.end(), [now](int a, int b) { return std::abs(static_cast<float>(a) - now) < std::abs(static_cast<float>(b) - now); });
    const int next = std::clamp(static_cast<int>(nearest - kZoomPercents.begin()) + steps, 0, static_cast<int>(kZoomPercents.size()) - 1);
    ui.session.settings().set("ui.zoom", kZoomPercents[static_cast<std::size_t>(next)] / 100.0);
}

void applyTheme(UiContext& ui, const std::string& id) {
    ui.session.settings().set("ui.theme", id);
    ui.theme = &findTheme(id);                      // the window does the same; where there is none somebody has to
    ui.requestFrame();
}

void applyLanguage(UiContext& ui, const std::string& id) {
    ui.session.settings().set("ui.language", id);
    ui.setLanguage(id);
}

std::vector<Segmented::Item> languageItems() {
    std::vector<Segmented::Item> items;
    for (const Language& l : languages()) items.push_back({l.id, {}, Caption(l.name)});
    return items;
}

int languageIndex(const UiContext& ui) {
    const auto& all = languages();
    const auto i = std::find_if(all.begin(), all.end(), [id = ui.language()](const Language& l) { return id == l.id; });
    return i == all.end() ? 0 : static_cast<int>(i - all.begin());
}

}  // namespace bitlody::ui
