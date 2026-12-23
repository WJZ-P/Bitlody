#include "ui/topbar/Pickers.h"

#include "api/ErrorText.h"
#include "core/Music.h"
#include "ui/controls/Button.h"
#include "ui/controls/Choice.h"
#include "ui/controls/List.h"
#include "ui/controls/Paint.h"
#include "ui/controls/TextField.h"
#include "ui/controls/Value.h"
#include "ui/overlay/Search.h"
#include "ui/topbar/Text.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::topbar {

namespace fonts = gfx::fonts;

namespace {

constexpr int kEdge = 8;

// ------------------------------------------------------------------------------------------- meter
class MeterPicker final : public View {
public:
    MeterPicker(UiContext& context, const SongState& state) : View(context), now_(state.meter()), field_(context, {"7/8", "7/8"}), where_(context, {}) {
        id = "meter_picker";
        const std::string now = std::to_string(now_.num) + "/" + std::to_string(now_.den);
        field_.id = "meter_picker.text";
        field_.staysOnReturn = true;
        field_.setAlign(Align::center);
        field_.setText(now);
        field_.onChange = [this](const std::string&) { field_.setInvalid(false); };
        field_.onCommit = [this](const std::string& text) { take(text); };
        field_.commitsOnLeave = false;
        addAndMakeVisible(field_);
        for (const char* const usual : kUsualMeters) {
            auto button = std::make_unique<Button>(ui, Caption(usual));
            button->id = std::string("meter_picker.") + usual;
            button->font = fonts::strong;
            button->setOn(now == usual);
            button->onClick = [this, usual] { take(usual); };
            addAndMakeVisible(*button);
            usual_.push_back(std::move(button));
        }
        // From where on? Usually the meter that is heard now is the one to change.
        const int from = state.map().barIndexAt(now_.pos), here = state.map().barIndexAt(state.playhead());
        elsewhere_ = here != from;
        if (elsewhere_) {
            const auto fromBar = [](int bar) { return Caption("From bar " + std::to_string(bar + 1), "从第 " + std::to_string(bar + 1) + " 小节起"); };
            where_.setItems({{"", "", fromBar(from), {"Change this meter", "修改现在的拍号"}}, {"", "", fromBar(here), {"Add a change at the playhead", "在播放头处换拍号"}}});
            where_.id = "meter_picker.where";
            hereBar_ = here + 1;
            addAndMakeVisible(where_);
        }
        setSize(4 * kButton + 3 * kGap + 2 * kEdge, kEdge + kField + kGap + 2 * kRow + kGap + kEdge + (elsewhere_ ? kGap + kWhere : 0));
    }

    void resized() override {
        field_.setBounds(kEdge, kEdge, getWidth() - 2 * kEdge, kField);
        const int top = kEdge + kField + kGap;
        for (std::size_t i = 0; i < usual_.size(); ++i) {
            const int column = static_cast<int>(i % 4), row = static_cast<int>(i / 4);
            usual_[i]->setBounds(kEdge + column * (kButton + kGap), top + row * (kRow + kGap), kButton, kRow);
        }
        if (elsewhere_) where_.setBounds(kEdge, top + 2 * (kRow + kGap), getWidth() - 2 * kEdge, kWhere);
    }

private:
    static constexpr int kButton = 54, kRow = 28, kGap = 6, kField = 28, kWhere = 26;

    void take(const std::string& text) {
        const auto meter = readMeter(text, now_);
        if (!meter) {
            field_.setInvalid(true);
            return;
        }
        Json params = {{"meter", std::to_string(meter->num) + "/" + std::to_string(meter->den)}};
        if (elsewhere_ && where_.index() == 1) params["at"] = std::to_string(hereBar_);
        UiContext& u = ui;                                  // closing deletes this view
        if (u.overlay != nullptr) u.overlay->close();
        u.run("meter_set", std::move(params));
    }

    const Meter now_;
    TextField field_;
    std::vector<std::unique_ptr<Button>> usual_;
    Segmented where_;
    bool elsewhere_ = false;
    int hereBar_ = 1;
};

// --------------------------------------------------------------------------------------------- key
// One octave of a piano. The root is lit, and the other notes of the scale have a dot.
class RootKeys final : public Control {
public:
    explicit RootKeys(UiContext& context) : Control(context) {
        id = "key_picker.root";
        hint = context.tr("Root of the key · The dots are the notes of the scale", "主音 · 圆点是音阶里的音");
    }
    std::function<void(int root)> onChoose;
    Key key;

    void draw(Canvas& c) override {
        for (const bool black : {false, true})
            for (int pitch = 0; pitch < 12; ++pitch)
                if (isBlackKey(pitch) == black) drawKey(c, pitch);
    }
    void tick(double dt) override {
        Control::tick(dt);
        for (int i = 0; i < 12; ++i) {
            const auto k = static_cast<std::size_t>(i);
            lit_[k].set(i == key.root ? 1.0f : 0.0f);
            dot_[k].set(inScale(i, key.root, key.scale) ? 1.0f : 0.0f);
            animate(lit_[k], dt);
            animate(dot_[k], dt);
        }
    }
    void mouseMove(const juce::MouseEvent& e) override {
        const int at = pitchAt(mouseX(e), mouseY(e));
        if (std::exchange(over_, at) != at) requestFrame();
    }
    void mouseExit(const juce::MouseEvent& e) override {
        over_ = -1;
        Control::mouseExit(e);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        if (!acceptPress(e)) return;
        if (const int at = pitchAt(mouseX(e), mouseY(e)); at >= 0) fire(onChoose, at);
    }

private:
    RectF keyArea(int pitch) const {
        static constexpr std::array<float, 12> kPlace{0.0f, 0.62f, 1.0f, 1.76f, 2.0f, 3.0f, 3.60f, 4.0f, 4.69f, 5.0f, 5.78f, 6.0f};      // left edges in white keys
        const float white = area().w / 7.0f, x = kPlace[static_cast<std::size_t>(pitch)] * white;
        return isBlackKey(pitch) ? RectF{x, 0.0f, white * 0.62f, area().h * 0.60f} : RectF{x, 0.0f, white, area().h};
    }
    int pitchAt(float x, float y) const {
        for (const bool black : {true, false})
            for (int pitch = 0; pitch < 12; ++pitch)
                if (isBlackKey(pitch) == black && keyArea(pitch).contains(x, y)) return pitch;
        return -1;
    }
    void drawKey(Canvas& c, int pitch) const {
        const Theme& t = theme();
        const auto k = static_cast<std::size_t>(pitch);
        const bool black = isBlackKey(pitch);
        const RectF r = keyArea(pitch).inset(black ? 0.0f : 0.75f, 0.0f);
        const float lit = std::clamp(lit_[k].value(), 0.0f, 1.0f), over = over_ == pitch ? 1.0f : 0.0f;
        const Color base = (black ? t.keyBlack.lighter(0.10f * over) : t.keyWhite.darker(0.07f * over)).mix(t.accent, lit);
        gfx::BoxStyle s;
        s.fill = base.lighter(black ? 0.06f : 0.0f);
        s.fillBottom = base.darker(black ? 0.10f : 0.05f);
        s.radius = black ? 3.0f : 4.0f;
        s.corners = gfx::bottomCorners;
        if (black) s.shadow = t.shadow, s.shadowBlur = 4.0f, s.shadowY = 1.5f;
        c.box(r, s);
        const Color ink = lit > 0.5f ? t.textOnAccent : black ? t.keyWhite.fade(0.75f) : t.keyText;
        c.text(fonts::tiny, r.cx(), r.bottom() - 6.0f, pitchClassName(pitch, usesFlats(key)), ink, Align::center);
        const float dot = std::clamp(dot_[k].value(), 0.0f, 1.0f) * (1.0f - lit);
        if (dot > 0.0f) c.circle(r.cx(), r.bottom() - 20.0f, 2.6f * dot, t.accent);
    }
    std::array<Spring, 12> lit_, dot_;
    int over_ = -1;
};

class KeyPicker final : public View {
public:
    explicit KeyPicker(UiContext& context) : View(context), field_(context, {"F# dorian, Bb, Am", "F# dorian、Bb、A 小调"}), roots_(context), list_(context) {
        id = "key_picker";
        field_.id = "key_picker.text";
        field_.staysOnReturn = true;
        field_.commitsOnLeave = false;
        field_.onChange = [this](const std::string& text) { search(text); };
        field_.onCommit = [this](const std::string&) { finish(); };
        field_.onKey = [this](const juce::KeyPress& key) {
            const int code = key.getKeyCode();
            const bool moves = code == juce::KeyPress::upKey || code == juce::KeyPress::downKey || code == juce::KeyPress::pageUpKey || code == juce::KeyPress::pageDownKey;
            return moves && list_.keyPressed(key);
        };
        roots_.onChoose = [this](int root) { choose({root, ui.project().key.scale}); };
        list_.id = "key_picker.scales";
        list_.typeToFind = false;
        list_.edge = Tint(&Theme::popup);
        list_.emptyText = {"No scale of this name", "没有这个音阶"};
        list_.paintRow = [this](Canvas& c, const ListView::RowPaint& row) { drawScale(c, row); };
        list_.onSelect = [this] {
            if (const auto* scale = current()) choose({ui.project().key.root, scale->id});
        };
        list_.onActivate = [this](int) { finish(); };
        for (View* v : {static_cast<View*>(&field_), static_cast<View*>(&roots_), static_cast<View*>(&list_)}) addAndMakeVisible(v);
        for (const auto& s : allScales()) names_.push_back({SearchText(s.name), SearchText(s.nameZh)});
        search({});
        setSize(kWidth, kEdge + kField + kEdge + kKeys + kEdge + kRows * static_cast<int>(list_.rowHeight) + 4);
    }
    ~KeyPicker() override {
        if (changed_) ui.doc().endGesture();                // from here on it is another step for undo
    }

    void resized() override {
        field_.setBounds(kEdge, kEdge, getWidth() - 2 * kEdge, kField);
        roots_.setBounds(kEdge, field_.getBottom() + kEdge, getWidth() - 2 * kEdge, kKeys);
        const int top = roots_.getBottom() + kEdge;
        list_.setBounds(kEdge / 2, top, getWidth() - kEdge, getHeight() - top - 4);
    }
    void tick(double) override {
        // What is being typed is shown before Return makes it true. Somebody else may also change the key while this is open.
        const Key& key = typed_ ? *typed_ : ui.project().key;
        if (key.root == roots_.key.root && key.scale == roots_.key.scale) return;
        roots_.key = key;
        showCurrent(false);
        requestFrame();
    }

private:
    static constexpr int kWidth = 292, kField = 28, kKeys = 66, kRows = 8;

    const ScaleDef* scaleAt(int row) const { return row >= 0 && row < static_cast<int>(rows_.size()) ? &allScales()[rows_[static_cast<std::size_t>(row)]] : nullptr; }
    const ScaleDef* current() const { return scaleAt(list_.current()); }

    void choose(const Key& key) {
        typed_.reset();
        changed_ = true;
        const auto r = ui.doc().edit(EditInfo(ui.tr("Set key", "设置调性"), Actor::user(), "topbar.key"), [&](Project& p) -> Result<void> {
            p.key = key;
            return {};
        });
        if (!r && ui.overlay != nullptr) ui.overlay->toast(errorText(r.error(), ui.chinese), Overlay::Tone::error);
        requestFrame();
    }

    // "dorian" looks for a scale, "D dorian" and "D" say which key.
    void search(const std::string& text) {
        rows_.clear();
        typed_ = readKey(text);
        const auto terms = searchTerms(text);
        const auto fits = [&](const SearchText& name) { return std::all_of(terms.begin(), terms.end(), [&](const auto& term) { return name.match(term) > 0.0f; }); };
        for (std::size_t i = 0; i < names_.size(); ++i)
            if (typed_ || fits(names_[i].first) || fits(names_[i].second)) rows_.push_back(i);
        list_.setRowCount(static_cast<int>(rows_.size()));
        roots_.key = typed_ ? *typed_ : ui.project().key;
        showCurrent(!text.empty());
        requestFrame();
    }
    void showCurrent(bool orFirst) {
        const auto at = std::find_if(rows_.begin(), rows_.end(), [&](std::size_t i) { return roots_.key.scale == allScales()[i].id; });
        if (at != rows_.end()) list_.setCurrent(static_cast<int>(at - rows_.begin()));
        else if (orFirst && !rows_.empty()) list_.setCurrent(0);
    }

    void finish() {
        if (const auto key = readKey(field_.text())) {
            choose(*key);
        } else if (const auto* scale = current()) {
            if (scale->id != ui.project().key.scale) choose({ui.project().key.root, scale->id});
        } else {
            field_.setInvalid(true);
            return;
        }
        if (ui.overlay != nullptr) ui.overlay->close();
    }

    // The name, and where its notes are among the twelve.
    void drawScale(Canvas& c, const ListView::RowPaint& paint) const {
        const auto* scale = scaleAt(paint.row);
        if (scale == nullptr) return;
        ListRow row;
        row.text = ui.tr(scale->name, scale->nameZh);
        list_.drawRow(c, paint, row);
        const Theme& t = theme();
        const float step = 8.0f, left = paint.area.right() - 12.0f - 12.0f * step;
        for (int i = 0; i < 12; ++i) {
            const bool in = std::find(scale->steps.begin(), scale->steps.end(), i) != scale->steps.end();
            const Color on = i == 0 ? t.accent : t.textDim.mix(t.text, paint.chosen);
            c.box({left + static_cast<float>(i) * step, paint.area.cy() - (in ? 4.0f : 1.0f), step - 3.0f, in ? 8.0f : 2.0f}, in ? on : t.textFaint.fade(0.45f), 1.0f);
        }
    }

    TextField field_;
    RootKeys roots_;
    ListView list_;
    std::vector<std::pair<SearchText, SearchText>> names_;
    std::vector<std::size_t> rows_;                         // places in allScales()
    std::optional<Key> typed_;
    bool changed_ = false;
};

// --------------------------------------------------------------------------------------- metronome
class MetronomeOptions final : public View {
public:
    explicit MetronomeOptions(UiContext& context)
        : View(context), volume_(context, ParamSpec::db("level", "Volume of the click", "节拍器音量", -40.0, 6.0, -9.0)),
          countIn_(context, {{"0", "", {"Off", "无"}}, {"1", "", {"1", "1"}}, {"2", "", {"2", "2"}}, {"3", "", {"3", "3"}}, {"4", "", {"4", "4"}}}), recording_(context, {"Always click while recording", "录音时总是响"}) {
        id = "metronome_options";
        volume_.id = "metronome_options.volume";
        volume_.showsBubble = false;
        volume_.onChange = [this](double db) { ui.run("metronome_toggle", {{"level", db}}); };
        countIn_.id = "metronome_options.count_in";
        countIn_.hint = ui.tr("Bars that are counted before recording starts", "录音开始前先数几个小节");
        countIn_.onChange = [this](int bars) { ui.run("metronome_toggle", {{"count_in", bars}}); };
        recording_.id = "metronome_options.recording";
        recording_.hint = ui.tr("Switches the metronome on when a recording starts, and back afterwards", "开始录音时自动打开节拍器，录完恢复原样");
        recording_.setOn(ui.session.settings().get(kClickWhileRecording, false));
        recording_.onToggle = [this](bool on) { ui.session.settings().set(kClickWhileRecording, on); };
        for (View* v : {static_cast<View*>(&volume_), static_cast<View*>(&countIn_), static_cast<View*>(&recording_)}) addAndMakeVisible(v);
        setSize(256, 3 * kRow + 2 * kEdge);
        tick(0.0);
    }

    void resized() override {
        const int left = 78, w = getWidth() - left - kEdge;
        volume_.setBounds(left, kEdge, w - 52, kRow);
        countIn_.setBounds(left, kEdge + kRow + 2, w, kRow - 4);
        recording_.setBounds(kEdge + 3, kEdge + 2 * kRow, getWidth() - 2 * kEdge - 3, kRow);
    }
    void tick(double) override {
        const auto now = ui.engine().settings();
        volume_.setValue(now.metronomeDb);
        countIn_.setIndex(std::clamp(now.countInBars, 0, 4));
    }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        const auto row = [](int i) { return static_cast<float>(kEdge + i * kRow); };
        c.textIn(fonts::body, {kEdge + 4.0f, row(0), 66.0f, kRow}, ui.tr("Volume", "音量"), t.textDim);
        c.textIn(fonts::small, {area().w - 60.0f, row(0), 60.0f - kEdge - 2.0f, kRow}, volume_.valueText(), t.text, Align::right);
        c.textIn(fonts::body, {kEdge + 4.0f, row(1), 66.0f, kRow}, ui.tr("Count-in", "预备拍"), t.textDim);
    }

private:
    static constexpr int kRow = 30;
    Slider volume_;
    Segmented countIn_;
    Switch recording_;
};

}  // namespace

void showMeterPicker(UiContext& ui, SongState& state, View& owner, RectF anchor) {
    if (ui.overlay == nullptr) return;
    state.update();
    ui.overlay->showPopup(std::make_unique<MeterPicker>(ui, state), owner, anchor);
}

void showKeyPicker(UiContext& ui, View& owner, RectF anchor) {
    if (ui.overlay != nullptr) ui.overlay->showPopup(std::make_unique<KeyPicker>(ui), owner, anchor);
}

void showMetronomeOptions(UiContext& ui, View& owner, RectF anchor) {
    if (ui.overlay != nullptr) ui.overlay->showPopup(std::make_unique<MetronomeOptions>(ui), owner, anchor);
}

}  // namespace bitlody::ui::topbar
