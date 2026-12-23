#include "ui/settings/Pages.h"
#include "ui/settings/Settings.h"

#include "ui/controls/Paint.h"
#include "ui/overlay/Shortcuts.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

// ------------------------------------------------------------------------------------ theme card
ThemeCard::ThemeCard(UiContext& context, const Theme& shows) : Control(context), shows_(shows) { id = "theme." + shows.id; }

void ThemeCard::setChosen(bool chosen) {
    on_ = chosen;
    requestFrame();
}

void ThemeCard::tick(double dt) {
    Control::tick(dt);
    chosen_.set(on_ ? 1.0f : 0.0f);
    animate(chosen_, dt);
}

void ThemeCard::mouseDown(const juce::MouseEvent& e) {
    if (acceptPress(e)) sink(mouseX(e), mouseY(e));
}
void ThemeCard::mouseUp(const juce::MouseEvent& e) {
    const bool held = press() > 0.5f;
    rise();
    if (held && area().contains(mouseX(e), mouseY(e))) applyTheme(ui, shows_.id);
}
bool ThemeCard::keyPressed(const juce::KeyPress& key) {
    if (!isActivation(key)) return Control::keyPressed(key);
    applyTheme(ui, shows_.id);
    return true;
}

// The window in small: bars, clips on their lanes, an editor with notes, a knob. All in the colours of that theme.
void ThemeCard::drawPicture(Canvas& c, RectF r) const {
    const Theme& t = shows_;
    const gfx::ScopedClip clip(c, r);
    c.box(r, t.window, 6.0f);
    const RectF top{r.x, r.y, r.w, 11.0f};
    c.box(top, {.fill = t.panel.lighter(0.05f), .radius = 6.0f, .corners = gfx::topCorners});
    c.circle(r.x + 9.0f, top.cy(), 2.6f, t.play);
    c.circle(r.x + 17.0f, top.cy(), 2.6f, t.record);
    c.box({r.x + r.w * 0.40f, r.y + 3.0f, r.w * 0.22f, 5.5f}, t.lcd, 1.5f);
    c.rect({r.x + r.w * 0.44f, r.y + 5.0f, r.w * 0.12f, 1.5f}, t.lcdText);

    const float x = r.x + 4.0f, y = r.y + 14.0f, w = r.w - 8.0f, h = r.h - 18.0f, upper = std::round(h * 0.54f);
    const RectF songs{x, y, w, upper}, editor{x, y + upper + 3.0f, w, h - upper - 3.0f};
    c.box(songs, t.panel, 3.0f);
    c.box(editor, t.panel, 3.0f);
    const float heads = std::round(w * 0.17f), lane = (songs.h - 4.0f) / 3.0f;
    struct Clip { int row; float from, to; int color; };
    static constexpr std::array<Clip, 6> clips = {{{0, 0.0f, 0.46f, 0}, {0, 0.5f, 0.94f, 0}, {1, 0.12f, 0.68f, 4}, {1, 0.72f, 1.0f, 4}, {2, 0.0f, 0.3f, 9}, {2, 0.34f, 0.84f, 9}}};
    const RectF lanes{songs.x + heads + 3.0f, songs.y + 2.0f, songs.w - heads - 5.0f, songs.h - 4.0f};
    for (int i = 0; i < 3; ++i) {
        const RectF row{lanes.x, lanes.y + lane * static_cast<float>(i), lanes.w, lane - 1.0f};
        c.rect(row, i % 2 == 0 ? t.laneA : t.laneB);
        c.box({songs.x + 2.0f, row.y, heads - 1.0f, row.h}, t.raised, 1.5f);
        c.rect({songs.x + 2.0f, row.y + 1.0f, 2.0f, row.h - 2.0f}, t.track(i == 0 ? 0 : i == 1 ? 4 : 9).base);
    }
    for (const auto& k : clips) {
        const RectF body{lanes.x + lanes.w * k.from, lanes.y + lane * static_cast<float>(k.row) + 0.5f, lanes.w * (k.to - k.from), lane - 2.0f};
        const TrackColors& own = t.track(k.color);
        c.box(body, own.clipTop, 1.5f);
        c.box({body.x, body.y, body.w, 3.0f}, own.clipHeader, 1.5f);
        for (int n = 0; n < static_cast<int>(body.w / 7.0f); ++n) c.rect({body.x + 3.0f + static_cast<float>(n) * 7.0f, body.y + 5.0f + static_cast<float>((n * 5 + k.row) % 4) * (body.h - 7.0f) / 4.0f, 4.0f, 1.2f}, own.note);
    }
    c.rect({lanes.x + lanes.w * 0.57f, songs.y + 1.0f, 1.0f, songs.h - 2.0f}, t.playhead);

    const RectF keys{editor.x + 2.0f, editor.y + 2.0f, 8.0f, editor.h - 4.0f}, notes{keys.right() + 1.0f, keys.y, editor.w - 40.0f, keys.h};
    c.rect(keys, t.keyWhite);
    const float step = notes.h / 7.0f;
    for (int i = 0; i < 7; ++i) {
        c.rect({notes.x, notes.y + step * static_cast<float>(i), notes.w, step}, i % 3 == 1 ? t.rowBlack : t.rowWhite);
        if (i % 3 == 1) c.rect({keys.x, notes.y + step * static_cast<float>(i), 5.0f, step}, t.keyBlack);
    }
    static constexpr std::array<float, 9> tune = {4, 3, 1, 2, 3, 5, 4, 2, 0};
    for (std::size_t i = 0; i < tune.size(); ++i) c.box({notes.x + notes.w * static_cast<float>(i) / 9.0f + 1.0f, notes.y + step * tune[i] + 0.5f, notes.w / 9.0f - 2.0f, step - 1.0f}, i == 5 || i == 6 ? t.accent : t.track(0).base, 1.2f);
    const float kx = editor.right() - 14.0f, ky = editor.cy();
    c.circle(kx, ky, 7.0f, t.raised);
    c.ring(kx, ky, 10.0f, 2.0f, -135.0f, 135.0f, t.line);
    c.ring(kx, ky, 10.0f, 2.0f, -135.0f, 50.0f, t.accent);
}

void ThemeCard::draw(Canvas& c) {
    const Theme& t = theme();
    const Overdraw room(c, area());
    const float sunk = std::max(0.0f, press()), lift = hover() * (1.0f - sunk);
    const RectF r = area().inset(1.5f + sunk).moved(0.0f, -lift), picture{r.x, r.y, r.w, r.h - 24.0f};
    c.shadow(picture.moved(0.0f, 2.0f + lift * 2.0f), 7.0f, 6.0f + lift * 6.0f, t.shadow.fade(0.5f + 0.4f * lift));
    drawPicture(c, picture);
    c.outline(picture, t.line.mix(t.textFaint, hover()), 6.0f);
    if (chosen_ > 0.01f) c.outline(picture.inset(-2.0f), t.accent.fade(chosen_), 8.0f, 2.0f);
    drawFocus(c, picture, 7.0f);
    const std::string& name = ui.tr(shows_.name, shows_.nameZh);
    const RectF words{r.x, picture.bottom() + 5.0f, r.w, 18.0f};
    const float mark = 17.0f * chosen_, w = c.measure(on_ ? fonts::strong : fonts::body, name) + mark;
    if (chosen_ > 0.01f) c.icon("check-circle.fill", words.cx() - w / 2.0f, words.cy() - 6.5f, 13.0f, t.accent.fade(chosen_));
    c.textIn(on_ ? fonts::strong : fonts::body, {words.cx() - w / 2.0f + mark, words.y, words.w, words.h}, name, t.textDim.mix(t.text, std::max(hover(), chosen_.value())));
}

// --------------------------------------------------------------------------------------- chooser
ThemeChooser::ThemeChooser(UiContext& context) : View(context) {
    for (const auto& t : allThemes()) {
        cards_.push_back(std::make_unique<ThemeCard>(ui, t));
        addAndMakeVisible(*cards_.back());
    }
}

namespace {
constexpr int kCardGap = 14, kCardLeast = 132;
int cardHeight(int width) { return static_cast<int>(std::lround(static_cast<float>(width) * 0.62f)) + 24; }
}  // namespace

int ThemeChooser::columnsFor(int width) const {
    const int most = std::max(1, (width + kCardGap) / (kCardLeast + kCardGap)), all = static_cast<int>(cards_.size());
    // Rather two full rows than one and a single card below it.
    return all <= most ? std::max(all, std::min(3, most)) : all % most == 1 && most > 2 ? most - 1 : most;
}

int ThemeChooser::heightFor(int width) const {
    const int columns = columnsFor(width), rows = (static_cast<int>(cards_.size()) + columns - 1) / columns;
    return rows * (cardHeight((width - (columns - 1) * kCardGap) / columns) + 8) - 8;
}

void ThemeChooser::resized() {
    const int columns = columnsFor(getWidth()), w = (getWidth() - (columns - 1) * kCardGap) / columns, h = cardHeight(w);
    for (int i = 0; i < static_cast<int>(cards_.size()); ++i) cards_[static_cast<std::size_t>(i)]->setBounds((i % columns) * (w + kCardGap), (i / columns) * (h + 8), w, h);
}

void ThemeChooser::tick(double) {
    if (std::exchange(shown_, ui.theme) == ui.theme) return;
    for (std::size_t i = 0; i < cards_.size(); ++i) cards_[i]->setChosen(&allThemes()[i] == ui.theme);
}

// ------------------------------------------------------------------------------------------ page
namespace {

class AppearancePage final : public Page {
public:
    explicit AppearancePage(UiContext& context) : Page(context) {
        form.group({"Theme", "主题"});
        themes_ = &form.block(std::make_unique<ThemeChooser>(ui), [this](int w) { return themes_->heightFor(w); }, true);

        form.group({"Language and size", "语言和大小"});
        language_ = &form.row({"Language", "语言"}).put(std::make_unique<Segmented>(ui, std::vector<Segmented::Item>{{"zh", {}, Caption("中文")}, {"en", {}, Caption("English")}}), 160, 28);
        language_->id = "settings.language";
        language_->onChange = [this](int i) {
            applyLanguage(ui, i == 0);
            refresh();
        };
        zoomRow_ = &form.row({"Interface size", "界面大小"});
        auto& smaller = zoomRow_->put(std::make_unique<IconButton>(ui, "minus", Caption{"Smaller", "缩小"}), 28, 28);
        smaller.id = "settings.zoom.out";
        smaller.onClick = [this] { stepZoom(ui, -1); };
        zoom_ = &zoomRow_->put(std::make_unique<Dropdown>(ui, std::vector<Dropdown::Option>()), 112, 28);
        zoom_->id = "settings.zoom";
        zoom_->font = fonts::body;
        zoom_->onChange = [this](int i) { ui.session.settings().set("ui.zoom", i == 0 ? Json() : Json(kZoomPercents[static_cast<std::size_t>(i - 1)] / 100.0)); };
        auto& larger = zoomRow_->put(std::make_unique<IconButton>(ui, "plus", Caption{"Larger", "放大"}), 28, 28);
        larger.id = "settings.zoom.in";
        larger.onClick = [this] { stepZoom(ui, 1); };

        form.group({"Motion and help", "动画和提示"});
        toggle({"Less motion", "减少动画"}, {"Panels, menus and particles appear without moving. Nothing else changes", "面板、菜单和粒子不再运动，其他都不变"}, "ui.reducedMotion", false, [this](bool on) { ui.reducedMotion = on; });
        toggle({"Tooltips", "工具提示"}, {"What a button does, when the pointer rests on it", "指针停在按钮上时说明它的作用"}, "ui.tooltips", true, {});
        knobs_ = &form.row({"Turning knobs", "旋钮的手势"}, {"How a knob follows the mouse", "鼠标怎样转动旋钮"})
                      .put(std::make_unique<Segmented>(ui, std::vector<Segmented::Item>{{"vertical", {}, {"Up and down", "上下拖"}}, {"circular", {}, {"Around", "绕圈转"}}}), 190, 28);
        knobs_->id = "settings.knobs";
        knobs_->onChange = [this](int i) { ui.session.settings().set("ui.knob_drag", i == 1 ? "circular" : "vertical"); };

        form.group({"Graphics", "图形"});
        toggle({"Draw without the graphics card", "不使用显卡绘制"}, {"Only when the picture flickers or stays black. Takes effect the next time Bitlody starts", "只在画面闪烁或黑屏时打开；下次启动时生效"}, "ui.softwareRendering", false, {});
        changed_ = ui.session.settings().changed.connect([this](const std::string& key) {
            if (key.rfind("ui.", 0) == 0) refresh();
        });
    }

    void refresh() override {
        const auto& s = ui.session.settings();
        language_->setIndex(ui.chinese ? 0 : 1);
        const float zoom = s.get("ui.zoom", 0.0f);                     // not there: automatic
        std::vector<Dropdown::Option> options = {{Caption{"Automatic", "自动"}}};
        int index = 0;
        for (std::size_t i = 0; i < kZoomPercents.size(); ++i) {
            options.push_back({Caption(std::to_string(kZoomPercents[i]) + "%")});
            if (std::abs(zoom * 100.0f - static_cast<float>(kZoomPercents[i])) < 0.5f) index = static_cast<int>(i) + 1;
        }
        zoom_->setOptions(std::move(options));
        zoom_->setIndex(index);
        const auto& keys = shortcuts(ui);
        zoomRow_->setNote({keys.text("ui.zoom_in") + " and " + keys.text("ui.zoom_out") + " change it anywhere", "随时可用 " + keys.text("ui.zoom_in") + " 和 " + keys.text("ui.zoom_out") + " 调整"});
        for (auto& [control, key, fallback] : switches_) control->setOn(s.get(key, fallback));
        knobs_->setIndex(s.get<std::string>("ui.knob_drag", "vertical") == "circular" ? 1 : 0);
        requestFrame();
    }

private:
    void toggle(Caption label, Caption note, const char* key, bool fallback, std::function<void(bool)> apply) {
        auto& control = form.row(std::move(label), std::move(note)).put(std::make_unique<Switch>(ui), 40, 22);
        control.id = std::string("settings.") + key;
        control.onToggle = [this, key = std::string(key), apply = std::move(apply)](bool on) {
            if (apply) apply(on);
            ui.session.settings().set(key, on);
        };
        switches_.push_back({&control, key, fallback});
    }

    ThemeChooser* themes_ = nullptr;
    Segmented *language_ = nullptr, *knobs_ = nullptr;
    Form::Row* zoomRow_ = nullptr;
    Dropdown* zoom_ = nullptr;
    struct Setting { Switch* control; std::string key; bool fallback; };
    std::vector<Setting> switches_;
    Connection changed_;
};

}  // namespace

std::unique_ptr<Page> createAppearancePage(UiContext& ui) { return std::make_unique<AppearancePage>(ui); }

}  // namespace bitlody::ui
