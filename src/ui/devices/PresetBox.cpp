#include "ui/devices/PresetBox.h"

#include "ui/Overlay.h"
#include "ui/controls/List.h"
#include "ui/controls/Paint.h"
#include "ui/controls/TextField.h"
#include "ui/overlay/Search.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

// ------------------------------------------------------------------------------------- in the title
PresetBox::PresetBox(DeviceLink& link) : Control(link.ui), link_(link) {
    id = "device." + link.id.str() + ".preset";
    deviceChanged();
    swap_.finish();
}

void PresetBox::deviceChanged() {
    const Device& d = link_.device();
    const auto* factory = devices::factoryPresetOf(d);
    const bool isType = (link_.spec != nullptr && d.name == link_.spec->name) || (d.isPlugin() && d.name == d.plugin.name);
    named_ = factory != nullptr || !isType;
    modified_ = devices::isModified(d);
    const std::string now = factory != nullptr ? ui.tr(factory->name, factory->nameZh) : isType ? ui.tr("Default", "默认") : d.name;
    if (now != text_) {
        before_ = std::exchange(text_, now);
        swap_.restart();
    }
    setTip({"Presets\nClick for the list; the arrows go to the one before and behind", "预设\n点击打开列表，两侧箭头切换上一个和下一个"});
    requestFrame();
}

int PresetBox::idealWidth() const { return static_cast<int>(std::ceil(ui.gfx.text.measure(fonts::small, text_) + 2.0f * kArrow + 16.0f)); }

void PresetBox::step(int by) {
    direction_ = by;
    ui.run("preset_apply", {{"device", link_.id.str()}, {"step", by}});
}

void PresetBox::open() {
    if (ui.overlay != nullptr) ui.overlay->showPopup(createPresetList(ui, link_.id), *this, area());
}

PresetBox::Part PresetBox::partAt(float x) const noexcept { return x < kArrow ? previous : x >= area().w - kArrow ? next : name; }

std::string PresetBox::describe() const {
    return (named_ ? ui.tr("Preset: ", "预设：") + text_ : std::string(ui.tr("Presets", "预设"))) + (modified_ ? ui.tr(" (changed)", "（已改动）") : "") + ui.tr("   ·   Click for the list, arrows for the next one", "   ·   点击打开列表，箭头切换");
}

void PresetBox::tick(double dt) {
    Control::tick(dt);
    animate(swap_, dt);
    open_.set(ui.overlay != nullptr && ui.overlay->isOpenFor(*this) ? 1.0f : 0.0f);
    animate(open_, dt);
}

void PresetBox::mouseMove(const juce::MouseEvent& e) {
    if (const Part now = partAt(mouseX(e)); now != over_) {
        over_ = now;
        requestFrame();
    }
}

void PresetBox::mouseExit(const juce::MouseEvent& e) {
    over_ = none;
    Control::mouseExit(e);
}

void PresetBox::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    over_ = pressed_ = partAt(mouseX(e));
    sink(mouseX(e), mouseY(e));
    if (pressed_ == name) open();
    else step(pressed_ == previous ? -1 : 1);
}

void PresetBox::mouseUp(const juce::MouseEvent& e) {
    pressed_ = none;
    rise();
    Control::mouseUp(e);
}

void PresetBox::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (!e.mods.isAltDown()) {
        Control::mouseWheelMove(e, wheel);
        return;
    }
    if (wheel.isInertial) return;
    notches_ += wheelNotches(wheel);
    if (std::abs(notches_) < 1.0f) return;
    step(notches_ > 0.0f ? -1 : 1);
    notches_ = 0.0f;
}

void PresetBox::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const RectF r = area();
    const float radius = paint::radius(t, r.h), h = std::max(hover(), open_.value());
    paint::inset(c, t, r, radius, h);
    if (open_ > 0.01f) c.outline(r, t.accent.withAlpha(0.8f * open_), radius);
    drawRipple(c, r, radius, t.text);
    const auto arrow = [&](Part part, const char* icon, float x) {
        const bool on = over_ == part && isHovered();
        if (on) c.box({x + 1.0f, 1.0f, kArrow - 2.0f, r.h - 2.0f}, t.raised.withAlpha(0.7f), radius - 1.0f);
        c.iconIn(icon, {x, 0.0f, kArrow, r.h}, 9.5f, on ? t.text : t.textFaint.mix(t.textDim, h));
    };
    arrow(previous, "caret-left", 0.0f);
    arrow(next, "caret-right", r.w - kArrow);

    const float star = modified_ ? 8.0f : 0.0f, move = 1.0f - swap_.easeOut(), way = 14.0f * static_cast<float>(direction_);
    const RectF room{kArrow + 2.0f, 0.0f, r.w - 2.0f * kArrow - 4.0f, r.h};
    const gfx::ScopedClip clip(c, room);
    const auto write = [&](const std::string& text, float dx, float alpha, bool marked) {
        if (alpha < 0.02f) return;
        const std::string shown = ui.gfx.text.elide(fonts::small, text, room.w - star);
        const float w = c.measure(fonts::small, shown), x = room.cx() - (w + star) / 2.0f + dx, y = (r.h + gfx::TextEngine::capHeight(fonts::small)) / 2.0f;
        c.text(fonts::small, x, y, shown, (named_ ? t.text : t.textDim).fade(alpha));
        if (marked) c.circle(x + w + 5.0f, r.h * 0.5f, 1.8f, t.accent.fade(alpha));
    };
    if (move > 0.0f && !before_.empty()) write(before_, -way * (1.0f - move), move, false);
    write(text_, way * move, 1.0f - move, modified_);
}

// ----------------------------------------------------------------------------------------- the list
namespace {

constexpr int kWidth = 280, kHeight = 380, kEdge = 8, kField = 26, kFoot = 30;

class PresetList final : public View {
public:
    PresetList(UiContext& context, DeviceId device) : View(context), device_(device), search_(context, {"Search presets", "搜索预设"}), list_(context), save_(context, {"Save as preset…", "保存为预设…"}, "floppy-disk", Button::Look::flat) {
        id = "preset_list";
        const Device* d = ui.project().findDevice(device_);
        if (d != nullptr) all_ = devices::presetsOf(ui, *d);
        original_ = d != nullptr ? d->name : std::string();
        for (const auto& p : all_) {
            SearchText title(p.text), other(p.factory != nullptr ? (ui.chinese ? p.factory->name : p.factory->nameZh) : p.name), words(p.category);
            texts_.push_back({std::move(title), std::move(other), std::move(words)});
        }
        search_.id = "preset_list.search";
        search_.staysOnReturn = true;
        search_.onChange = [this](const std::string& text) { filter(text); };
        search_.onCommit = [this](const std::string&) { keep(); };
        search_.onKey = [this](const juce::KeyPress& key) {
            const int code = key.getKeyCode();
            if (code == juce::KeyPress::escapeKey) {
                giveBack();
                return true;
            }
            const bool moves = code == juce::KeyPress::upKey || code == juce::KeyPress::downKey || code == juce::KeyPress::pageUpKey || code == juce::KeyPress::pageDownKey;
            return moves && list_.keyPressed(key);
        };
        list_.id = "preset_list.list";
        list_.typeToFind = false;
        list_.emptyText = {"No presets yet", "还没有预设"};
        list_.emptyIcon = "magnifying-glass";
        list_.rowAt = [this](int i) { return row(rows_[static_cast<std::size_t>(i)]); };
        list_.onSelect = [this] { listen(); };
        list_.onActivate = [this](int) { keep(); };
        list_.onTrailing = [this](int i) { forget(rows_[static_cast<std::size_t>(i)].preset); };
        save_.id = "preset_list.save";
        save_.align = Align::left;
        save_.onClick = [this] {
            UiContext* context = &ui;
            const DeviceId id = device_;
            context->overlay->close();                      // this list is gone now
            devices::savePreset(*context, id);
        };
        addAndMakeVisible(search_);
        addAndMakeVisible(list_);
        addAndMakeVisible(save_);
        filter({});
        for (std::size_t i = 0; i < rows_.size(); ++i)
            if (rows_[i].preset >= 0 && all_[static_cast<std::size_t>(rows_[i].preset)].name == original_) list_.setCurrent(static_cast<int>(i));
        setSize(kWidth, kHeight);
    }
    void resized() override {
        search_.setBounds(kEdge, kEdge, getWidth() - 2 * kEdge, kField);
        list_.setBounds(kEdge / 2, 2 * kEdge + kField, getWidth() - kEdge, getHeight() - 2 * kEdge - kField - kFoot);
        save_.setBounds(kEdge / 2, getHeight() - kFoot + 1, getWidth() - kEdge, kFoot - 5);
    }
    void parentHierarchyChanged() override {
        if (getParentComponent() != nullptr) search_.takeFocus();
    }
    // When the list has the keyboard, after a click on a row.
    bool keyPressed(const juce::KeyPress& key) override {
        if (!key.isKeyCode(juce::KeyPress::escapeKey)) return View::keyPressed(key);
        giveBack();
        return true;
    }
    void draw(Canvas& c) override { c.rect({static_cast<float>(kEdge), area().h - static_cast<float>(kFoot) - 1.0f, area().w - 2.0f * static_cast<float>(kEdge), c.hairline()}, theme().lineSoft); }

private:
    struct Row { int preset = -1; std::string heading; };
    struct Texts { SearchText title, other, words; };

    ListRow row(const Row& r) const {
        ListRow out;
        if (r.preset < 0) {
            out.text = r.heading;
            out.header = true;
            return out;
        }
        const auto& p = all_[static_cast<std::size_t>(r.preset)];
        out.text = p.text;
        out.strong = p.name == original_;
        if (searching_) out.detail = p.category;
        if (p.user) {
            out.icon = "user";
            out.trailing = "trash";
        }
        return out;
    }

    void filter(const std::string& typed) {
        rows_.clear();
        const auto terms = searchTerms(typed);
        searching_ = !terms.empty();
        list_.emptyText = searching_ ? Caption{"Nothing found", "没有找到"} : Caption{"No presets yet", "还没有预设"};
        if (!searching_) {
            const auto group = [&](bool user) {
                std::vector<std::string> names;
                for (const auto& p : all_)
                    if (p.user == user && std::find(names.begin(), names.end(), p.category) == names.end()) names.push_back(p.category);
                for (const auto& name : names) {
                    rows_.push_back({-1, user ? (name.empty() ? ui.tr("Yours", "我的预设") : ui.tr("Yours: ", "我的预设：") + name) : name.empty() ? ui.tr("Presets", "预设") : name});
                    for (std::size_t i = 0; i < all_.size(); ++i)
                        if (all_[i].user == user && all_[i].category == name) rows_.push_back({static_cast<int>(i), {}});
                }
            };
            group(true);
            group(false);
        } else {
            std::vector<std::pair<float, int>> hits;
            for (std::size_t i = 0; i < all_.size(); ++i) {
                float score = 0.0f;
                bool fits = true;
                for (const auto& term : terms) {
                    const float best = std::max({texts_[i].title.match(term), texts_[i].other.match(term) * 0.95f, texts_[i].words.match(term) * 0.6f});
                    fits = fits && best > 0.0f;
                    score += best;
                }
                if (fits) hits.emplace_back(score, static_cast<int>(i));
            }
            std::stable_sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
            for (const auto& [score, i] : hits) rows_.push_back({i, {}});
        }
        list_.setSelection({});
        list_.setRowCount(static_cast<int>(rows_.size()));
        list_.scrollToTop();
        requestFrame();
    }

    bool mineIsLast() const {
        const auto& doc = ui.session.document();
        return entry_ != 0 && doc.historyPosition() > 0 && doc.history()[doc.historyPosition() - 1].id == entry_;
    }

    // Plays the selected preset in the song. All that were tried are one undo step in the end: the one before is
    // taken back first, unless somebody else has changed something meanwhile.
    void listen() {
        const int i = list_.current();
        if (i < 0 || i >= static_cast<int>(rows_.size()) || rows_[static_cast<std::size_t>(i)].preset < 0) return;
        const std::string name = all_[static_cast<std::size_t>(rows_[static_cast<std::size_t>(i)].preset)].name;
        if (ui.project().findDevice(device_) == nullptr) return;
        if (mineIsLast()) ui.doc().undo();
        entry_ = 0;
        if (!ui.run("preset_apply", {{"device", device_.str()}, {"preset", name}})) return;
        const auto& doc = ui.doc();
        if (doc.historyPosition() > 0) entry_ = doc.history()[doc.historyPosition() - 1].id;
        requestFrame();
    }
    void keep() {
        if (list_.current() < 0 && !rows_.empty()) {        // Return right after typing: the best match
            for (std::size_t i = 0; i < rows_.size(); ++i)
                if (rows_[i].preset >= 0) {
                    list_.setCurrent(static_cast<int>(i));
                    listen();
                    break;
                }
        }
        ui.overlay->close();
    }
    void giveBack() {
        if (mineIsLast()) ui.doc().undo();
        entry_ = 0;
        ui.overlay->close();
    }
    void forget(int preset) {
        const auto& p = all_[static_cast<std::size_t>(preset)];
        const Device* d = ui.project().findDevice(device_);
        if (!p.user || d == nullptr) return;
        UiContext* context = &ui;
        const Json params = {{"device", d->isPlugin() ? d->plugin.name : d->type}, {"name", p.name}};
        const std::string name = p.name;
        context->overlay->close();
        context->overlay->showDialog(context->tr("Delete the preset?", "删除预设？"), name + context->tr("\nThis cannot be undone.", "\n此操作无法撤销。"),
                                     {{context->tr("Cancel", "取消"), DialogButton::Role::cancel, {}}, {context->tr("Delete", "删除"), DialogButton::Role::danger, [context, params] { context->run("preset_remove", params); }}});
    }

    const DeviceId device_;
    SearchField search_;
    ListView list_;
    Button save_;
    std::vector<devices::Preset> all_;
    std::vector<Texts> texts_;
    std::vector<Row> rows_;
    std::string original_;
    std::uint64_t entry_ = 0;                               // of the history: the preset that is being tried
    bool searching_ = false;
};

}  // namespace

std::unique_ptr<View> createPresetList(UiContext& ui, DeviceId device) { return std::make_unique<PresetList>(ui, device); }

}  // namespace bitlody::ui
