#include "ui/settings/Pages.h"

#include "ui/controls/Paint.h"
#include "ui/overlay/Shortcuts.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <set>
#include <utility>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {

// ---------------------------------------------------------------------------------------- one key
// Waits for the new key of one action. The keys it has are shown as tags that can be removed. A key that does
// something else already is only taken after a second look.
class KeyCatcher final : public Control {
public:
    KeyCatcher(UiContext& context, std::string id)
        : Control(context), shortcut_(std::move(id)), reset_(context, {"Standard keys", "恢复默认"}, "arrow-counter-clockwise", Button::Look::flat), take_(context, {"Use it here", "改到这里"}, {}, Button::Look::primary),
          done_(context, {"Done", "完成"}) {
        this->id = "settings.shortcuts.catcher";
        reset_.id = "settings.shortcuts.reset_one";
        reset_.onClick = [this] {
            keys().reset(shortcut_);
            pending_.reset();
            refresh();
        };
        take_.id = "settings.shortcuts.take";
        take_.onClick = [this] { takeOver(); };
        done_.id = "settings.shortcuts.done";
        done_.onClick = [this] { if (ui.overlay != nullptr) ui.overlay->close(); };
        for (Button* b : {&reset_, &take_, &done_}) {
            b->focusable = false;                   // every key belongs to the catcher
            addAndMakeVisible(*b);
        }
        setSize(380, 212);
        refresh();
    }

    bool keyPressed(const juce::KeyPress& key) override {
        if (key.isKeyCode(juce::KeyPress::escapeKey)) return false;      // closes the popup
        const KeyCombo combo = KeyCombo::from(key);
        if (pending_ && combo.code == juce::KeyPress::returnKey && !combo.main && !combo.alt && !combo.shift) {
            takeOver();
            return true;
        }
        pending_ = combo;
        others_ = keys().alsoOn(combo, shortcut_);
        if (others_.empty()) takeOver();
        else refresh();
        return true;
    }

    void draw(Canvas& c) override {
        const Theme& t = theme();
        const Shortcut& s = *keys().byId(shortcut_);
        c.textIn(fonts::title, {16.0f, 12.0f, area().w - 32.0f, 20.0f}, ui.tr(s.title, s.titleZh), t.text);
        if (chips_.empty()) c.textIn(fonts::body, {16.0f, 40.0f, 240.0f, 24.0f}, ui.tr("No key yet", "还没有快捷键"), t.textFaint);
        const RectF field{16.0f, 76.0f, area().w - 32.0f, 46.0f};
        paint::inset(c, t, field, 6.0f);
        c.outline(field, t.accent.withAlpha(0.35f + 0.65f * found_), 6.0f, 1.5f);
        if (pending_) c.textIn(fonts::title, field, pending_->text(Shortcuts::isMac()), t.text, Align::center);
        else c.textIn(fonts::body, field, ui.tr("Press the new key", "请按下新的快捷键"), t.textDim, Align::center);
        std::string words = ui.tr("Esc closes this", "按 Esc 关闭");
        if (pending_ && !others_.empty()) {
            const Shortcut& o = *others_.front();
            words = ui.tr("Belongs to \"", "这个键现在是“") + ui.tr(o.title, o.titleZh) + (others_.size() > 1 ? ui.tr("\" and others", "”等") : ui.tr("\"", "”"));
            c.icon("warning", 17.0f, 132.0f, 14.0f, t.warn);
        }
        c.textIn(fonts::small, {pending_ && !others_.empty() ? 37.0f : 17.0f, 130.0f, area().w - 50.0f, 18.0f}, words, t.textDim);
    }
    void resized() override {
        reset_.setBounds(12, getHeight() - 40, reset_.idealWidth(), 28);
        done_.setBounds(getWidth() - 16 - 76, getHeight() - 40, 76, 28);
        take_.setBounds(done_.getX() - 8 - take_.idealWidth(), getHeight() - 40, take_.idealWidth(), 28);
        int x = 16;
        for (auto& chip : chips_) {
            chip->setBounds(x, 40, chip->idealWidth(), 24);
            x += chip->getWidth() + 6;
        }
    }
    void tick(double dt) override {
        Control::tick(dt);
        animate(found_, dt);
        if (dirty_) refresh();
    }

private:
    Shortcuts& keys() const { return shortcuts(ui); }

    void takeOver() {
        if (!pending_) return;
        const KeyCombo key = *std::exchange(pending_, std::nullopt);
        for (const Shortcut* other : std::exchange(others_, {})) {
            auto left = other->keys;
            left.erase(std::remove(left.begin(), left.end(), key), left.end());
            keys().set(other->id, std::move(left));
        }
        auto mine = keys().byId(shortcut_)->keys;
        mine.erase(std::remove(mine.begin(), mine.end(), key), mine.end());
        mine.insert(mine.begin(), key);             // menus show the first one
        keys().set(shortcut_, std::move(mine));
        found_.trigger();
        refresh();
    }
    void refresh() {
        dirty_ = false;
        chips_.clear();
        const Shortcut& s = *keys().byId(shortcut_);
        for (const auto& key : s.keys) {
            auto chip = std::make_unique<Chip>(ui, Caption(key.text(Shortcuts::isMac())));
            chip->focusable = false;
            chip->onRemove = [this, key] {
                auto left = keys().byId(shortcut_)->keys;
                left.erase(std::remove(left.begin(), left.end(), key), left.end());
                keys().set(shortcut_, std::move(left));
                dirty_ = true;                      // not now: the tag that was clicked is still in its handler
                requestFrame();
            };
            addAndMakeVisible(*chip);
            chips_.push_back(std::move(chip));
        }
        take_.setVisible(pending_ && !others_.empty());
        reset_.setEnabled(s.keys != s.defaults);
        resized();
        requestFrame();
    }

    const std::string shortcut_;
    std::vector<std::unique_ptr<Chip>> chips_;
    std::optional<KeyCombo> pending_;               // pressed, but it means something else
    std::vector<const Shortcut*> others_;
    Button reset_, take_, done_;
    Flash found_{0.6f};
    bool dirty_ = false;
};

// ------------------------------------------------------------------------------------------- list
class KeyList final : public ListView {
public:
    using ListView::ListView;
    std::function<void(int row)> onEdit;
    void mouseUp(const juce::MouseEvent& e) override {
        const int row = rowAtY(mouseY(e));
        const bool click = !e.mouseWasDraggedSinceMouseDown() && !e.mods.isPopupMenu() && mouseX(e) < area().w - 30.0f && area().contains(mouseX(e), mouseY(e));
        ListView::mouseUp(e);
        if (click && row >= 0) fire(onEdit, row);
    }
};

class ShortcutsPage final : public Page {
public:
    explicit ShortcutsPage(UiContext& context) : Page(context) {
        auto head = std::make_unique<Head>(ui);
        head_ = head.get();
        form.block(std::move(head), [](int) { return Head::kHeight; }, true);
        head_->search.onChange = [this](const std::string&) { fill(); };
        head_->reset.onClick = [this] {
            ui.overlay->showDialog(ui.tr("Bring back the standard keys?", "恢复全部默认快捷键？"), ui.tr("All keys that you have changed are lost.", "你改过的快捷键都会丢失。"),
                                   {{ui.tr("Cancel", "取消"), DialogButton::Role::cancel, {}}, {ui.tr("Reset all", "全部恢复"), DialogButton::Role::danger, [this] { shortcuts(ui).resetAll(); }}});
        };
        list_ = &form.block(std::make_unique<KeyList>(ui), [this](int) { return std::max(120, getHeight() - Head::kHeight - 8); }, true);
        list_->id = "settings.shortcuts.list";
        list_->rowHeight = 28.0f;
        list_->sunken = true;
        list_->typeToFind = false;
        list_->emptyText = {"Nothing is called like this", "没有找到"};
        list_->rowAt = [this](int i) { return describe(i); };
        list_->paintRow = [this](Canvas& c, const ListView::RowPaint& p) { drawKeys(c, p); };
        list_->onEdit = [this](int i) { edit(i); };
        list_->onActivate = [this](int i) { edit(i); };
        list_->onTrailing = [this](int i) {
            if (const Shortcut* s = rows_[static_cast<std::size_t>(i)].shortcut) shortcuts(ui).reset(s->id);
        };
        changed_ = shortcuts(ui).changed.connect([this] { fill(); });
        fill();
    }

    void refresh() override { fill(); }
    void shown(bool visible) override {
        if (visible) head_->search.startTyping();
    }

private:
    static std::string example() { return KeyCombo::parse("ctrl+d")->text(Shortcuts::isMac()); }
    struct Head final : View {
        static constexpr int kHeight = 38;
        explicit Head(UiContext& context) : View(context), search(context, Caption{"Action or key, e.g. split or " + example(), "搜索动作或按键，例如“切开”或 " + example()}), reset(context, {"Reset all", "全部恢复默认"}, "arrow-counter-clockwise") {
            search.id = "settings.shortcuts.search";
            reset.id = "settings.shortcuts.reset";
            addAndMakeVisible(search);
            addAndMakeVisible(reset);
        }
        void resized() override {
            const int w = reset.idealWidth();
            reset.setBounds(getWidth() - w - 2, 1, w, 28);
            search.setBounds(2, 1, getWidth() - w - 14, 28);
        }
        SearchField search;
        Button reset;
    };
    struct Row { const Shortcut* shortcut = nullptr; std::string text; bool changed = false, conflict = false; };

    static std::string plain(std::string text) { return fromJuce(toJuce(text).toLowerCase().removeCharacters(" ")); }

    void fill() {
        const auto& keys = shortcuts(ui);
        const std::string wanted = plain(head_->search.text());
        std::set<const Shortcut*> clashing;
        for (const auto& c : keys.conflicts()) {
            // The standard keys overlap on purpose here and there (a panel has its own meaning for the arrows).
            if (c.first->keys == c.first->defaults && c.second->keys == c.second->defaults) continue;
            clashing.insert(c.first);
            clashing.insert(c.second);
        }
        rows_.clear();
        std::optional<ShortcutGroup> group;
        for (const auto& s : keys.all()) {
            std::string text = plain(s.title + s.titleZh);
            for (const auto& k : s.keys) text += "|" + plain(k.text(Shortcuts::isMac())) + "|" + plain(k.describe());
            if (text.find(wanted) == std::string::npos) continue;
            if (group != s.group) rows_.push_back({nullptr, nameOf(s.group, ui.chinese)});
            group = s.group;
            rows_.push_back({&s, ui.tr(s.title, s.titleZh), s.keys != s.defaults, clashing.count(&s) > 0});
        }
        list_->setRowCount(static_cast<int>(rows_.size()));
        head_->reset.setEnabled(std::any_of(keys.all().begin(), keys.all().end(), [](const Shortcut& s) { return s.keys != s.defaults; }));
        requestFrame();
    }

    ListRow describe(int i) const {
        const Row& row = rows_[static_cast<std::size_t>(i)];
        ListRow r;
        r.text = row.text;
        r.header = row.shortcut == nullptr;
        if (row.changed) {
            r.trailing = "arrow-counter-clockwise";
            r.trailingOn = true;
        }
        return r;
    }

    void drawKeys(Canvas& c, const ListView::RowPaint& p) {
        const Row& row = rows_[static_cast<std::size_t>(p.row)];
        list_->drawRow(c, p, describe(p.row));
        if (row.shortcut == nullptr) return;
        const Theme& t = theme();
        float x = p.area.right() - 34.0f;
        if (row.shortcut->keys.empty()) c.textIn(fonts::small, {x - 120.0f, p.area.y, 120.0f, p.area.h}, p.hover > 0.5f ? ui.tr("Click to set a key", "点击设置按键") : "–", t.textFaint, Align::right);
        for (auto it = row.shortcut->keys.rbegin(); it != row.shortcut->keys.rend(); ++it) {
            const std::string text = it->text(Shortcuts::isMac());
            const float w = std::max(22.0f, c.measure(fonts::small, text) + 14.0f);
            x -= w;
            const RectF cap{x, p.area.cy() - 10.0f, w, 19.0f};
            c.box(cap, {.fill = t.raised.mix(t.raisedHover, p.hover), .radius = 4.0f, .border = row.changed ? t.accent.withAlpha(0.7f) : t.line, .highlight = t.highlight});
            c.textIn(fonts::small, cap, text, t.text, Align::center);
            x -= 5.0f;
        }
        if (row.conflict) c.icon("warning", x - 16.0f, p.area.cy() - 7.0f, 14.0f, t.warn);
    }

    void edit(int i) {
        const Shortcut* s = rows_[static_cast<std::size_t>(i)].shortcut;
        if (s == nullptr || ui.overlay == nullptr) return;
        auto catcher = std::make_unique<KeyCatcher>(ui, s->id);
        const juce::Component::SafePointer<View> view(catcher.get());
        const RectF row = list_->rowArea(i);
        ui.overlay->showPopup(std::move(catcher), *list_, {row.right() - 200.0f, row.y, 190.0f, row.h});
        if (view != nullptr) view->takeFocus();
    }

    Head* head_ = nullptr;
    KeyList* list_ = nullptr;
    std::vector<Row> rows_;
    Connection changed_;
};

}  // namespace

std::unique_ptr<Page> createShortcutsPage(UiContext& ui) { return std::make_unique<ShortcutsPage>(ui); }

}  // namespace bitlody::ui
