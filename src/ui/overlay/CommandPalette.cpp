#include "ui/overlay/CommandPalette.h"

#include "ui/controls/Scroll.h"
#include "ui/controls/TextField.h"
#include "ui/overlay/OverlayView.h"
#include "ui/overlay/PaletteItems.h"
#include "ui/overlay/Shortcuts.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <utility>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {

constexpr const char* kRecentSetting = "palette.recent";
constexpr std::size_t kMostRecent = 12;
constexpr float kWidth = 600.0f, kHead = 46.0f, kRow = 31.0f, kHeading = 22.0f, kPad = 6.0f;     // in units
constexpr int kVisibleRows = 10;

// One line of the list.
struct Line {
    enum class Does { item, answer, run, askAi };
    Does does = Does::item;
    std::size_t item = 0;                   // for `item`: index in the search
    Json value;                             // for `item` and `answer`: what is answered with it
    std::string title, note, shortcut, icon, heading;
    std::string arrow;                      // "Set tempo → 128": what comes behind the arrow
    Color color{0, 0, 0, 0};
    std::vector<bool> used;                 // characters of the title that were typed
    bool on = false, asks = false;          // asks: Tab leads to more
    float y = 0.0f, h = 0.0f;               // with the heading
};

void drawTitle(Canvas& c, float x, float baseline, const std::string& text, const std::vector<bool>& used, Color plain, Color typed) {
    std::size_t from = 0, at = 0, n = 0;
    bool lit = !used.empty() && used[0];
    while (at < text.size()) {
        const std::size_t start = at;
        gfx::nextCodepoint(text, at);
        if (const bool now = n < used.size() && used[n]; now != lit) {
            x += c.text(fonts::body, x, baseline, std::string_view(text).substr(from, start - from), lit ? typed : plain);
            from = start;
            lit = now;
        }
        ++n;
    }
    c.text(fonts::body, x, baseline, std::string_view(text).substr(from), lit ? typed : plain);
}

// ----------------------------------------------------------------------------------------- the list
class PaletteList final : public View {
public:
    explicit PaletteList(UiContext& context) : View(context) {
        id = "palette.list";
        addAndMakeVisible(bar_);
        bar_.onMove = [this] { placeRows(); };
    }

    std::function<void(int line, float x, float y)> onChoose;       // a click; local coordinates
    std::function<void()> onSelect;

    void show(std::vector<Line> lines, int selected) {
        lines_ = std::move(lines);
        height_ = 0.0f;
        for (auto& l : lines_) {
            l.y = height_;
            l.h = kRow + (l.heading.empty() ? 0.0f : kHeading);
            height_ += l.h;
        }
        while (rows_.size() < lines_.size()) {
            rows_.push_back(std::make_unique<Row>(*this, static_cast<int>(rows_.size())));
            addChildComponent(*rows_.back());
        }
        selected_ = flashed_ = -1;
        resting_ = keepsSelected_ = true;   // the list changed below the pointer: that is no choice
        select(selected, true);
        scroller_.moveTo(0.0, false);
        resized();
    }
    const std::vector<Line>& lines() const noexcept { return lines_; }
    float contentHeight() const noexcept { return height_; }
    int selected() const noexcept { return selected_; }

    void select(int line, bool atOnce = false) {
        if (line < 0 || line >= static_cast<int>(lines_.size())) return;
        const Line& l = lines_[static_cast<std::size_t>(line)];
        mark_.set(l.y + l.h - kRow);
        if (atOnce || ui.reducedMotion) mark_.snap(mark_.target());
        if (selected_ != line) {
            selected_ = line;
            if (onSelect) onSelect();
        }
        requestFrame();
    }
    void step(int by) {
        const int n = static_cast<int>(lines_.size());
        if (n == 0) return;
        resting_ = true;
        const bool page = std::abs(by) > 1;
        select(page ? std::clamp(selected_ + by, 0, n - 1) : (selected_ + by + n) % n);
        reveal(!ui.reducedMotion);
        placeRows();
    }
    void flash(int line, float x, float y) {
        flashed_ = line;
        flashX_ = x;
        flashY_ = y;
        if (!ui.reducedMotion) flash_.restart();
        requestFrame();
    }
    // Middle of a line, for a choice that was made with the keyboard.
    float middleOf(int line) const {
        const Line& l = lines_[static_cast<std::size_t>(line)];
        return l.y + l.h - kRow / 2 - static_cast<float>(scroller_.position());
    }

    void resized() override {
        bar_.setBounds(getWidth() - ScrollBar::kThickness - 1, 0, ScrollBar::kThickness, getHeight());
        scroller_.setExtent(height_, area().h);
        if (keepsSelected_ && selected_ >= 0) reveal(false);        // the current choice of a long list, while the box is still growing
        placeRows();
    }
    void tick(double dt) override {
        bool busy = mark_.step(dt);
        busy = flash_.step(dt) || busy;
        if (scroller_.step(dt)) {
            placeRows();
            busy = true;
        }
        if (busy) requestFrame();
    }
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override {
        scroller_.moveBy(-wheelDistance(wheel.deltaY, wheel), !wheel.isSmooth && !ui.reducedMotion);
        bar_.wake();
        placeRows();
        resting_ = keepsSelected_ = false;
        pointer(e);
    }

    void draw(Canvas& c) override {
        const Theme& t = theme();
        const float top = -static_cast<float>(scroller_.position()), width = area().w - 2 * kPad;
        if (selected_ >= 0) {
            c.setSnap(!mark_.moving());
            drawRowHighlight(c, t, {kPad, top + mark_, width, kRow}, 1.0f);
            c.setSnap(true);
        }
        if (flashed_ >= 0 && !flash_.done()) {
            const Line& l = lines_[static_cast<std::size_t>(flashed_)];
            c.ripple({kPad, top + l.y + l.h - kRow, width, kRow}, t.controlRadius + 1.0f, flashX_, flashY_, 14.0f + flash_.easeOut() * (width + 20.0f), 60.0f, t.accent.withAlpha(0.75f * (1.0f - flash_.linear())));
        }
        for (std::size_t i = 0; i < lines_.size(); ++i) {
            const Line& l = lines_[i];
            if (top + l.y + l.h < 0 || top + l.y > area().h) continue;
            if (!l.heading.empty()) c.textIn(fonts::tiny, {kPad + 10.0f, top + l.y + 3.0f, width, kHeading - 3.0f}, l.heading, rowInk(t, false).detail);
            drawLine(c, l, {kPad, top + l.y + l.h - kRow, width, kRow}, static_cast<int>(i) == selected_);
        }
    }

private:
    // Catches the mouse and carries the id ("palette.0") for tests and AIs.
    class Row final : public View {
    public:
        Row(PaletteList& list, int line) : View(list.ui), list_(list), line_(line) { id = "palette." + std::to_string(line); }
        void mouseEnter(const juce::MouseEvent& e) override { list_.pointer(e); }
        void mouseMove(const juce::MouseEvent& e) override { list_.pointer(e); }
        void mouseDown(const juce::MouseEvent&) override {
            list_.resting_ = false;
            list_.select(line_);
        }
        void mouseUp(const juce::MouseEvent& e) override {
            const auto p = e.getEventRelativeTo(&list_).position;
            if (area().contains(mouseX(e), mouseY(e)) && list_.onChoose) list_.onChoose(line_, p.x, p.y);
        }

    private:
        PaletteList& list_;
        const int line_;
    };

    void reveal(bool smooth) {
        const Line& l = lines_[static_cast<std::size_t>(selected_)];
        scroller_.reveal(l.y, l.y + l.h, kRow * 0.6f, smooth);
    }

    // The pointer chooses only once it moves: the palette may have come up below it, and the keyboard has the last word.
    void pointer(const juce::MouseEvent& e) {
        const auto p = e.getEventRelativeTo(this).position;
        if (!pointer_) pointer_ = p;
        if (resting_ && pointer_->getDistanceFrom(p) < 2.0f) return;
        resting_ = false;
        pointer_ = p;
        const float y = p.y + static_cast<float>(scroller_.position());
        for (std::size_t i = 0; i < lines_.size(); ++i)
            if (const Line& l = lines_[i]; y >= l.y + l.h - kRow && y < l.y + l.h) select(static_cast<int>(i));
    }

    void placeRows() {
        for (std::size_t i = 0; i < rows_.size(); ++i) {
            rows_[i]->setVisible(i < lines_.size());
            if (i < lines_.size()) rows_[i]->setBounds(static_cast<int>(kPad), static_cast<int>(std::lround(lines_[i].y + lines_[i].h - kRow - scroller_.position())), getWidth() - 2 * static_cast<int>(kPad), static_cast<int>(kRow));
        }
        requestFrame();
    }

    void drawLine(Canvas& c, const Line& l, RectF r, bool on) {
        const Theme& t = theme();
        const RowInk ink = rowInk(t, on);
        const float baseline = r.cy() + gfx::TextEngine::capHeight(fonts::body) / 2;
        const Color iconInk = l.does == Line::Does::askAi ? t.ai : l.color.visible() ? l.color : ink.icon;
        if (l.icon.empty() && l.color.visible()) c.circle(r.x + 17.0f, r.cy(), 6.0f, l.color.lighter(0.1f), l.color.darker(0.05f), t.line.withAlpha(0.35f), 1.0f);
        else if (!l.icon.empty()) c.icon(l.icon, r.x + 9.0f, r.cy() - 8.0f, 16.0f, iconInk);

        float right = r.right() - 12.0f;
        if (!l.shortcut.empty()) {
            c.textIn(fonts::small, {r.x, r.y, right - r.x, r.h}, l.shortcut, ink.detail, Align::right);
            right -= c.measure(fonts::small, l.shortcut) + 14.0f;
        }
        if (l.on) {
            c.icon("check", right - 13.0f, r.cy() - 7.0f, 14.0f, t.accent);
            right -= 22.0f;
        }
        if (on && l.asks) {                 // the key itself, drawn as a small key
            const std::string more = ui.tr("Tab  options", "Tab  选项");
            const float w = c.measure(fonts::tiny, more) + 14.0f;
            c.outline({right - w, r.cy() - 8.5f, w, 17.0f}, ink.detail.withAlpha(0.35f), 5.0f);
            c.textIn(fonts::tiny, {right - w, r.cy() - 8.5f, w, 17.0f}, more, ink.detail, Align::center);
            right -= w + 12.0f;
        }
        const float x = r.x + 36.0f;
        const std::string title = ui.gfx.text.elide(fonts::body, l.title, right - x);
        drawTitle(c, x, baseline, title, l.used, ink.text, ink.typed);
        float after = x + c.measure(fonts::body, title) + 10.0f;
        if (!l.arrow.empty() && right - after > 40.0f) {
            c.icon("arrow-right", after - 2.0f, r.cy() - 6.0f, 12.0f, ink.detail);
            after += 18.0f;
            c.textIn(fonts::strong, {after, r.y, right - after, r.h}, l.arrow, ink.typed);
            after += c.measure(fonts::strong, l.arrow) + 10.0f;
        }
        if (!l.note.empty() && right - after > 30.0f) c.textIn(fonts::small, {after, r.y + 0.5f, right - after, r.h}, l.note, ink.detail);
    }

    std::vector<Line> lines_;
    std::vector<std::unique_ptr<Row>> rows_;
    float height_ = 0.0f;
    int selected_ = -1, flashed_ = -1;
    Scroller scroller_;
    ScrollBar bar_{ui, scroller_};
    Spring mark_{0.0f, 0.085f};
    Progress flash_{0.16f};
    float flashX_ = 0.0f, flashY_ = 0.0f;
    std::optional<juce::Point<float>> pointer_;
    bool resting_ = true;                   // the pointer has not moved since the list or the choice changed
    bool keepsSelected_ = false;            // the selected line stays in view when the size changes
};

// -------------------------------------------------------------------------------------- the palette
class PaletteFloater final : public Floater {
public:
    PaletteFloater(OverlayView& host, UiContext& context, PaletteOffer offer, std::string text)
        : Floater(host, context, 0.12f, 0.075f), search_(std::move(offer.items), context.session.settings().get<std::vector<std::string>>(kRecentSetting, {}), context.chinese), askAi_(std::move(offer.askAi)), firstText_(std::move(text)) {
        id = "palette_layer";
        field_.id = "palette";
        field_.bare = true;
        field_.font = gfx::Font{gfx::Face::regular, 14.0f};
        field_.commitsOnLeave = false;
        field_.staysOnReturn = true;
        field_.onKey = [this](const juce::KeyPress& key) { return fieldKey(key); };
        field_.onChange = [this](const std::string&) { refresh(); };
        list_.onChoose = [this](int line, float x, float y) { choose(line, x, y); };
        addAndMakeVisible(field_);
        addAndMakeVisible(list_);
    }

    void write(const std::string& text) {
        leaveQuestions();
        field_.replaceAll(text);
        field_.startTyping(false);
        refresh();
    }

    // ---- Floater
    void opened() override {
        write(firstText_);
        height_.snap(height_.target());
        place();
    }
    void windowResized() override { place(); }
    void closing() override {
        // What the items do belongs to others, and may be gone while the picture fades.
        for (auto& i : search_.items()) i.run = nullptr;
        askAi_ = nullptr;
    }
    std::string hintText() override {
        return asking_ ? ui.tr("Enter: done · Tab: next question · Esc: back", "Enter 完成 · Tab 下一项 · Esc 返回") : ui.tr("↑↓ choose · Enter runs · Tab: options · Esc closes", "↑↓ 选择 · Enter 执行 · Tab 选项 · Esc 关闭");
    }
    void mouseDown(const juce::MouseEvent& e) override {
        if (!box().contains(mouseX(e), mouseY(e))) host_.close(*this);
    }
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override {}
    bool keyPressed(const juce::KeyPress& key) override { return isOpen() && fieldKey(key); }     // when something took the keyboard from the field

    void tick(double dt) override {
        bool busy = presence_.step(dt);
        if (ui.reducedMotion) {
            height_.snap(height_.target());
            chip_.snap(chip_.target());
        }
        if (chip_.step(dt) || height_.step(dt)) {
            place();
            busy = true;
        }
        if (busy) requestFrame();
        opacity = isOpen() ? std::min(1.0f, 0.45f + presence_.eased()) : presence_.linear();
        slideY = isOpen() ? (1.0f - presence_.eased()) * -6.0f : 0.0f;
    }

    void draw(Canvas& c) override {
        const Theme& t = theme();
        const RectF b = box();
        const float radius = t.popupRadius + 2.0f, p = presence_.eased();
        if (!isOpen()) c.setDissolve((1.0f - presence_.linear()) * 0.8f);
        {
            const gfx::ScopedAlpha fade(c, isOpen() ? p : 1.0f);
            c.shadow(b.moved(0, 14), radius, 30, t.shadow);
            c.shadow(b.moved(0, 2), radius, 6, t.shadow.fade(0.6f));
        }
        const auto body = [&] {
            drawFloatingBody(c, t, b, radius);
            if (!asking_) c.icon("magnifying-glass", b.x + 15.0f, b.y + kHead / 2 - 8.0f, 16.0f, t.textDim);
            else drawChip(c, b);
            c.rect({b.x + 1.0f, b.y + kHead, b.w - 2.0f, c.hairline()}, t.lineSoft.mix(t.textFaint, 0.15f));
            if (list_.lines().empty()) c.textIn(fonts::body, {b.x + 17.0f, b.y + kHead, b.w - 34.0f, b.h - kHead}, nothingText(), t.textDim);
        };
        if (!isOpen() || p >= 1.0f) {
            body();
            return;
        }
        const float originX = static_cast<float>(getX()) + slideX, originY = static_cast<float>(getY()) + slideY;
        drawUnfolding(c, b, Edge::top, p, originX, originY, body);
        const UnfoldStrips parts = unfoldStrips(b, Edge::top, p, c.scale(), originX, originY);
        c.pushClip(parts.count > 0 && parts.strips[0].dissolve <= 0.0f ? parts.strips[0].clip : RectF{});
        clipped_ = true;
    }
    void drawOver(Canvas& c) override {
        if (std::exchange(clipped_, false)) c.popClip();
        c.setDissolve(0.0f);
    }

private:
    // What is being asked, while it is.
    struct Asking {
        std::size_t item = 0;
        std::vector<PaletteQuestion> questions;
        std::size_t at = 0;                 // the question on show
        Json answers = Json::object();
        std::string typedBefore;            // what found the item, for the way back
    };
    PaletteQuestion& question() { return asking_->questions[asking_->at]; }
    bool isMissing(const PaletteQuestion& q) const { return q.required && !asking_->answers.contains(q.param); }

    RectF box() const {
        const float w = std::min(kWidth, area().w - 40.0f);
        return {std::round((area().w - w) / 2), std::round(std::max(kWindowMargin, area().h * 0.13f)), w, std::round(kHead + height_)};
    }
    float listHeight() const noexcept {
        if (list_.lines().empty()) return 40.0f;
        const float room = area().h - box().y - kHead - 3 * kWindowMargin - 24.0f, most = std::min(static_cast<float>(kVisibleRows) * kRow + kRow * 0.55f, std::max(3.0f * kRow, room));
        return std::min(list_.contentHeight() + 2 * kPad, most);
    }
    void place() {
        const RectF b = box();
        const int x = static_cast<int>(b.x), y = static_cast<int>(b.y), w = static_cast<int>(b.w);
        const int left = asking_ ? 12 + static_cast<int>(std::lround(chip_)) : 40;
        field_.setBounds(x + left, y + 8, w - left - 14, static_cast<int>(kHead) - 16);
        list_.setBounds(x, y + static_cast<int>(kHead + kPad), w, std::max(0, static_cast<int>(std::lround(height_ - 2 * kPad))));
        requestFrame();
    }
    std::string nothingText() const {
        const std::string typed = field_.text();
        if (typed.empty()) return ui.tr("Nothing to choose from", "没有可选的内容");
        return ui.tr("Nothing found for \"", "没有找到“") + typed + ui.tr("\"", "”，换个词或拼音首字母试试");
    }

    // ---- The list
    void refresh() {
        field_.setInvalid(false);
        int selected = 0;
        std::vector<Line> lines = asking_ ? answerLines(selected) : itemLines();
        list_.show(std::move(lines), selected);
        height_.set(listHeight());
        requestFrame();
        place();
    }

    std::vector<Line> itemLines() {
        std::vector<Line> lines;
        const std::string typed = field_.text();
        bool first = true, wasRecent = false;
        for (auto& hit : search_.find(typed)) {
            const PaletteItem& item = search_.items()[hit.item];
            Line l;
            l.item = hit.item;
            l.title = item.title.in(ui);
            l.note = item.note.in(ui);
            if (const std::string& other = ui.chinese ? item.title.en : item.title.zh; hit.byOtherName && !other.empty()) l.note = other + (l.note.empty() ? "" : " · " + l.note);
            l.icon = item.icon;
            l.color = item.color;
            l.shortcut = item.shortcut;
            l.used = std::move(hit.used);
            l.on = item.on;
            l.asks = hit.answer.empty() && !item.params.empty() && !questionsFor(ui, item).empty();
            l.arrow = hit.answer;
            l.value = hit.answer;
            if (typed.empty() && (first || wasRecent != hit.recent)) l.heading = hit.recent ? ui.tr("Recent", "最近使用") : ui.tr("Everything you can do", "全部操作");
            first = false;
            wasRecent = hit.recent;
            lines.push_back(std::move(l));
        }
        if (askAi_ && !searchTerms(typed).empty()) {
            Line l;
            l.does = Line::Does::askAi;
            l.title = ui.tr("Ask AI: ", "交给 AI：") + typed;
            l.icon = "sparkle.fill";
            lines.push_back(std::move(l));
        }
        return lines;
    }

    std::vector<Line> answerLines(int& selected) {
        std::vector<Line> lines;
        const PaletteQuestion& q = question();
        const std::string typed = field_.text();
        const auto terms = searchTerms(typed);
        const PaletteItem& item = search_.items()[asking_->item];
        const bool complete = std::none_of(asking_->questions.begin(), asking_->questions.end(), [this](const PaletteQuestion& other) { return isMissing(other); });
        if (terms.empty() && complete && !(item.asksFirst && asking_->answers.empty())) {
            Line l;
            l.does = Line::Does::run;
            l.title = item.title.in(ui);
            l.note = asking_->answers.empty() ? ui.tr("as usual", "按默认值执行") : std::string();
            l.icon = "play.fill";
            lines.push_back(std::move(l));
        }
        if (q.choices.empty()) {
            Line l;
            l.does = Line::Does::answer;
            l.value = typed;
            l.title = q.title.in(ui);
            l.arrow = typed;
            l.note = typed.empty() ? q.hint.in(ui) : std::string();
            l.icon = "pencil-simple";
            if (typed.empty()) {
                if (!lines.empty()) return lines;       // running it is the only thing to do here
                l.icon = "info";
            }
            lines.push_back(std::move(l));
            return lines;
        }
        for (const auto& choice : q.choices) {
            Line l;
            l.does = Line::Does::answer;
            l.value = choice.value;
            l.title = choice.title.in(ui);
            l.color = choice.color;
            l.on = asking_->answers.contains(q.param) && asking_->answers[q.param] == choice.value;
            if (!terms.empty()) {
                const SearchText title(l.title), other(choice.title.en);
                std::vector<bool> used;
                bool all = true;
                for (const auto& term : terms) {
                    std::vector<bool> these;
                    if (title.match(term, &these) > 0.0f) {
                        used.resize(these.size(), false);
                        for (std::size_t i = 0; i < these.size(); ++i)
                            if (these[i]) used[i] = true;
                    } else {
                        all = all && other.match(term) > 0.0f;
                    }
                }
                if (!all) continue;
                l.used = std::move(used);
            }
            if (l.on) selected = static_cast<int>(lines.size());
            lines.push_back(std::move(l));
        }
        return lines;
    }

    // ---- Input
    bool fieldKey(const juce::KeyPress& key) {
        if (!isOpen()) return false;
        const auto mods = key.getModifiers();
        const auto is = [&](int code) { return key.isKeyCode(code); };
        if (const Shortcut* s = shortcuts(ui).find(key, scope::everywhere); s != nullptr && s->id == "palette.open") host_.close(*this);
        else if (is(juce::KeyPress::downKey)) list_.step(1);
        else if (is(juce::KeyPress::upKey)) list_.step(-1);
        else if (is(juce::KeyPress::pageDownKey)) list_.step(kVisibleRows - 1);
        else if (is(juce::KeyPress::pageUpKey)) list_.step(1 - kVisibleRows);
        else if (is(juce::KeyPress::returnKey)) chooseSelected();
        else if (is(juce::KeyPress::tabKey)) mods.isShiftDown() ? back() : forward();
        else if (is(juce::KeyPress::escapeKey)) asking_ ? leaveAndRefresh() : host_.close(*this);
        else if (is(juce::KeyPress::backspaceKey) && asking_ && field_.isEmpty()) back();
        else return false;
        return true;
    }

    void chooseSelected() {
        if (const int at = list_.selected(); at >= 0) choose(at, box().w * 0.15f, list_.middleOf(at));
    }
    void choose(int index, float x, float y) {
        if (!isOpen() || index < 0 || index >= static_cast<int>(list_.lines().size())) return;
        const Line line = list_.lines()[static_cast<std::size_t>(index)];       // a copy: the list is about to change
        list_.select(index);
        list_.flash(index, x, y);
        switch (line.does) {
            case Line::Does::askAi: {
                const auto ask = askAi_;
                const std::string sentence = field_.text();
                host_.close(*this);
                ask(sentence);
                return;
            }
            case Line::Does::run: finish(asking_->item, asking_->answers); return;
            case Line::Does::answer:
                if (line.value.is_string() && line.value.get<std::string>().empty()) return;        // nothing typed yet
                asking_->answers[question().param] = line.value;
                for (std::size_t i = 0; i < asking_->questions.size(); ++i)
                    if (isMissing(asking_->questions[i])) {
                        ask(i);
                        return;
                    }
                finish(asking_->item, asking_->answers);
                return;
            case Line::Does::item: break;
        }
        const PaletteItem& item = search_.items()[line.item];
        const auto questions = questionsFor(ui, item);
        if (!line.arrow.empty() && !questions.empty()) {
            finish(line.item, {{questions.front().param, line.value}});
            return;
        }
        if (!questions.empty() && (item.asksFirst || questions.front().required)) startAsking(line.item);
        else finish(line.item, Json::object());
    }

    void finish(std::size_t index, Json answers) {
        const PaletteItem& item = search_.items()[index];
        const auto run = item.run;
        const std::string chosen = item.id;
        if (answers.empty()) {
            // Away first: it may open a dialog, or a menu, or close the window.
            auto& settings = ui.session.settings();
            host_.close(*this);
            if (run && run(answers)) remember(settings, chosen);
            return;
        }
        // Values can be wrong ("tempo abc"). Then a message says why, and the palette waits for a better one.
        const juce::Component::SafePointer<juce::Component> alive(this);
        auto& settings = ui.session.settings();
        const bool done = run && run(answers);
        if (done) remember(settings, chosen);
        if (alive == nullptr || !isOpen()) return;
        if (done) host_.close(*this);
        else field_.setInvalid(true);
    }

    static void remember(Settings& settings, const std::string& chosen) {
        if (chosen.empty()) return;
        auto recent = settings.get<std::vector<std::string>>(kRecentSetting, {});
        recent.erase(std::remove(recent.begin(), recent.end(), chosen), recent.end());
        recent.insert(recent.begin(), chosen);
        if (recent.size() > kMostRecent) recent.resize(kMostRecent);
        settings.set(kRecentSetting, recent);
    }

    // ---- Questions
    void startAsking(std::size_t item) {
        auto questions = questionsFor(ui, search_.items()[item]);
        if (questions.empty()) return;
        Asking a;
        a.item = item;
        a.questions = std::move(questions);
        a.typedBefore = field_.text();
        asking_ = std::move(a);
        ask(0);
    }
    void ask(std::size_t question) {
        asking_->at = question;
        const PaletteQuestion& q = asking_->questions[question];
        chipText_ = search_.items()[asking_->item].title.in(ui);
        for (const auto& other : asking_->questions)
            if (const auto it = asking_->answers.find(other.param); it != asking_->answers.end() && other.param != q.param) chipText_ += " · " + answerText(other, *it);
        chipText_ = ui.gfx.text.elide(fonts::small, chipText_, 250.0f);
        chip_.set(ui.gfx.text.measure(fonts::small, chipText_) + 30.0f);
        field_.placeholder = Caption(q.title.en + (q.hint.en.empty() || !q.choices.empty() ? "" : ": " + q.hint.en), q.title.zh + (q.hint.zh.empty() || !q.choices.empty() ? "" : "：" + q.hint.zh));
        const auto given = asking_->answers.find(q.param);
        field_.replaceAll(q.choices.empty() && given != asking_->answers.end() && given->is_string() ? given->get<std::string>() : std::string());
        field_.startTyping(true);
        refresh();
    }
    std::string answerText(const PaletteQuestion& q, const Json& value) const {
        for (const auto& c : q.choices)
            if (c.value == value) return q.choices.front().value.is_boolean() ? q.title.in(ui) + (value.get<bool>() ? "" : ui.tr(": no", "：否")) : c.title.in(ui);
        return value.is_string() ? value.get<std::string>() : value.dump();
    }
    void leaveQuestions() {
        asking_.reset();
        chip_.snap(0.0f);
        field_.placeholder = {"What would you like to do?", "想做什么？中文、英文、拼音首字母都行"};
    }
    void leaveAndRefresh() {
        const std::string before = asking_->typedBefore;
        write(before);
    }
    // Tab: from an item to what it can be told, from one question to the next.
    void forward() {
        if (!asking_) {
            const int at = list_.selected();
            if (at < 0) return;
            if (const Line& l = list_.lines()[static_cast<std::size_t>(at)]; l.does == Line::Does::item && l.asks) startAsking(l.item);
            return;
        }
        // Takes along what was typed or chosen, but not a choice that is only highlighted because one has to be.
        const int at = list_.selected();
        if (at >= 0)
            if (const Line& l = list_.lines()[static_cast<std::size_t>(at)]; l.does == Line::Does::answer && !field_.isEmpty()) asking_->answers[question().param] = l.value;
        ask((asking_->at + 1) % asking_->questions.size());
    }
    void back() {
        if (!asking_) return;
        if (asking_->at == 0) leaveAndRefresh();
        else ask(asking_->at - 1);
    }

    void drawChip(Canvas& c, RectF b) const {
        const Theme& t = theme();
        const RectF r{b.x + 12.0f, b.y + kHead / 2 - 11.0f, chip_, 22.0f};
        if (r.w < 8.0f) return;
        c.box(r, t.accent.mix(t.popup, 0.78f), 6.0f);
        const gfx::ScopedClip clip(c, r);
        const float baseline = r.cy() + gfx::TextEngine::capHeight(fonts::small) / 2;
        const float w = c.text(fonts::small, r.x + 9.0f, baseline, chipText_, t.text);
        c.icon("caret-right", r.x + 12.0f + w, r.cy() - 5.0f, 10.0f, t.textDim);
    }

    PaletteSearch search_;
    std::function<void(const std::string&)> askAi_;
    std::string firstText_;
    TextField field_{ui};
    PaletteList list_{ui};
    std::optional<Asking> asking_;
    std::string chipText_;
    Spring height_{0.0f, 0.11f}, chip_{0.0f, 0.11f};
    bool clipped_ = false;
};

}  // namespace

void openCommandPalette(UiContext& ui, const std::string& text) {
    auto* const overlay = dynamic_cast<OverlayView*>(ui.overlay);
    if (overlay == nullptr || overlay->isModal()) return;
    if (auto* open = dynamic_cast<PaletteFloater*>(overlay->top())) {
        if (text.empty()) overlay->close(*open);
        else open->write(text);
        return;
    }
    PaletteOffer offer;
    offer.items = paletteItems(ui);
    overlay->paletteOpening(offer);
    overlay->open(std::make_unique<PaletteFloater>(*overlay, ui, std::move(offer), text), nullptr);
}

Connection offerInPalette(UiContext& ui, std::function<void(PaletteOffer&)> fn) {
    auto* const overlay = dynamic_cast<OverlayView*>(ui.overlay);
    return overlay != nullptr ? overlay->paletteOpening.connect(std::move(fn)) : Connection();
}

}  // namespace bitlody::ui
