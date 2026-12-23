#include "ui/pianoroll/Transform.h"

#include "core/Edit.h"
#include "dsp/Oscillator.h"
#include "ui/Overlay.h"
#include "ui/controls/Controls.h"
#include "ui/pianoroll/Stroke.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <map>
#include <memory>
#include <utility>

namespace bitlody::ui::roll {

namespace {

// -------------------------------------------------------------------------------------- the changes
struct GridChoice { Tick ticks; bool triplets; const char* name; };
constexpr GridChoice kGrids[] = {{0, false, "Current grid"}, {960, false, "1/4"}, {480, false, "1/8"}, {480, true, "1/8 T"}, {240, false, "1/16"}, {240, true, "1/16 T"}, {120, false, "1/32"}, {120, true, "1/32 T"}};

ParamSpec gridParam() {
    std::vector<std::string> names, namesZh;
    for (const auto& g : kGrids) {
        names.emplace_back(g.name);
        namesZh.emplace_back(g.ticks == 0 ? "当前网格" : g.name);
    }
    return ParamSpec::choice("grid", "Grid", "网格", names, 0, namesZh);
}

GridChoice gridOf(double value, const Roll& roll) {
    const GridChoice g = kGrids[std::clamp(static_cast<int>(std::lround(value)), 0, static_cast<int>(std::size(kGrids)) - 1)];
    return g.ticks == 0 ? GridChoice{roll.grid.straight(), roll.grid.triplets(), ""} : g;
}

double percent(double value) noexcept { return value / 100.0; }

Tick ticksOf(double ms, const Roll& roll) { return static_cast<Tick>(std::lround(ms / 1000.0 * roll.tempo().bpmAt(static_cast<double>(roll.frame().start)) / 60.0 * static_cast<double>(kTicksPerBeat))); }

// Calls fn(ids) for the notes of each chord, those that start (nearly) together.
template <class Fn>
void eachChord(const MidiContent& m, const std::vector<NoteId>& which, Fn&& fn) {
    std::vector<NoteId> chord;
    Tick start = 0;
    for (const auto& n : m.notes) {
        if (std::find(which.begin(), which.end(), n.id) == which.end()) continue;
        if (!chord.empty() && n.start - start >= kTicksPerBeat / 16) {
            fn(chord);
            chord.clear();
        }
        if (chord.empty()) start = n.start;
        chord.push_back(n.id);
    }
    if (!chord.empty()) fn(chord);
}

}  // namespace

const Transform& quantizeTransform() {
    static const Transform t{"quantize", {"Quantize", "量化"}, "magnet-straight",
        {gridParam(), ParamSpec::percent("strength", "Strength", "强度", 100), ParamSpec::percent("swing", "Swing", "摇摆", 0), ParamSpec::toggle("starts", "Note starts", "对齐起点", true), ParamSpec::toggle("ends", "Note ends", "对齐终点", false)},
        [](MidiContent& m, const std::vector<NoteId>& which, const std::vector<double>& v, const Roll& roll) {
            const GridChoice g = gridOf(v[0], roll);
            edit::Quantize q;
            q.grid = g.ticks;
            q.triplets = g.triplets;
            q.strength = percent(v[1]);
            q.swing = percent(v[2]);
            q.start = v[3] > 0.5;
            q.end = v[4] > 0.5;
            q.origin = -roll.frame().origin;            // the bars of the song, wherever the clip begins
            if (q.start || q.end) (void)edit::quantizeNotes(m, which, q);
        }};
    return t;
}

const Transform& strumTransform() {
    static const Transform t{"strum", {"Strum", "扫弦"}, "guitar",
        {ParamSpec::linear("time", "Time", "间隔", 1, 80, 18, "ms"), ParamSpec::choice("direction", "Direction", "方向", {"Up", "Down", "Alternate"}, 0, {"从低到高", "从高到低", "交替"})},
        [](MidiContent& m, const std::vector<NoteId>& which, const std::vector<double>& v, const Roll& roll) {
            const Tick step = std::max<Tick>(1, ticksOf(v[0], roll));
            const int direction = static_cast<int>(std::lround(v[1]));
            const MidiContent before = m;
            int number = 0;
            eachChord(before, which, [&](const std::vector<NoteId>& chord) {
                const bool down = direction == 1 || (direction == 2 && number % 2 == 1);
                ++number;
                if (chord.size() > 1) (void)edit::strumNotes(m, chord, down ? -step : step);
            });
        }};
    return t;
}

const Transform& humanizeTransform() {
    static const Transform t{"humanize", {"Humanize", "人性化"}, "hand-tap",
        {ParamSpec::linear("timing", "Timing", "时间", 0, 40, 8, "ms"), ParamSpec::whole("velocity", "Velocity", "力度", 0, 40, 8), ParamSpec::percent("length", "Length", "长度", 0, 0, 50), ParamSpec::whole("take", "Take", "版本", 1, 32, 1)},
        [](MidiContent& m, const std::vector<NoteId>& which, const std::vector<double>& v, const Roll& roll) {
            edit::Humanize h;
            h.timing = ticksOf(v[0], roll);
            h.velocity = static_cast<int>(std::lround(v[1]));
            h.length = percent(v[2]);
            h.seed = static_cast<std::uint32_t>(std::lround(v[3]));
            (void)edit::humanizeNotes(m, which, h);
        }};
    return t;
}

const Transform& chopTransform() {
    static const Transform t{"chop", {"Chop", "切碎"}, "scissors",
        {gridParam(), ParamSpec::percent("gate", "Gate", "时值", 100, 10, 100), ParamSpec::linear("fade", "Velocity curve", "力度变化", -60, 60, 0, "%")},
        [](MidiContent& m, const std::vector<NoteId>& which, const std::vector<double>& v, const Roll& roll) {
            const GridChoice g = gridOf(v[0], roll);
            const Tick step = g.triplets ? g.ticks * 2 / 3 : g.ticks;
            std::vector<Note> pieces;
            for (auto& n : m.notes) {
                if (std::find(which.begin(), which.end(), n.id) == which.end() || n.length <= step) continue;
                const Note whole = n;
                const int parts = static_cast<int>((whole.length + step - 1) / step);
                for (int i = 0; i < parts; ++i) {
                    Note p = whole;
                    p.start = whole.start + i * step;
                    p.length = std::max(edit::kShortest, static_cast<Tick>(static_cast<double>(std::min(step, whole.end() - p.start)) * percent(v[1])));
                    const double along = parts > 1 ? static_cast<double>(i) / (parts - 1) : 0.0;
                    p.velocity = static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(whole.velocity * (1.0 + percent(v[2]) * (v[2] < 0.0 ? along : along - 1.0)))), 1, 127));
                    if (i == 0) {
                        n = p;
                    } else {
                        p.id = {};                      // gets a new one when it is stored
                        pieces.push_back(p);
                    }
                }
            }
            m.notes.insert(m.notes.end(), pieces.begin(), pieces.end());
        }};
    return t;
}

const Transform& velocityTransform() {
    static const Transform t{"velocity", {"Velocity", "力度"}, "chart-line",
        {ParamSpec::percent("scale", "Scale", "比例", 100, 0, 200), ParamSpec::whole("add", "Add", "加减", -64, 64, 0), ParamSpec::whole("random", "Random", "随机", 0, 60, 0)},
        [](MidiContent& m, const std::vector<NoteId>& which, const std::vector<double>& v, const Roll&) {
            (void)edit::scaleVelocity(m, which, percent(v[0]), static_cast<int>(std::lround(v[1])));
            const double range = v[2];
            if (range < 0.5) return;
            dsp::Random random(7);
            for (auto& n : m.notes) {
                const double by = random.bipolar() * range;                        // drawn for every note, so that the others keep theirs
                if (std::find(which.begin(), which.end(), n.id) != which.end()) n.velocity = static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(n.velocity + by)), 1, 127));
            }
        }};
    return t;
}

const Transform& rampTransform() {
    static const Transform t{"ramp", {"Velocity ramp", "力度渐变"}, "line-segment", {ParamSpec::whole("from", "From", "开始", 1, 127, 60), ParamSpec::whole("to", "To", "结束", 1, 127, 115)},
        [](MidiContent& m, const std::vector<NoteId>& which, const std::vector<double>& v, const Roll&) { (void)edit::rampVelocity(m, which, static_cast<int>(std::lround(v[0])), static_cast<int>(std::lround(v[1]))); }};
    return t;
}

// ------------------------------------------------------------------------------------------ panel
namespace {

class TransformPanel final : public View {
public:
    static constexpr int kWidth = 292, kRow = 28, kTop = 34, kLabel = 78;

    TransformPanel(UiContext& context, Roll& roll, const Transform& transform)
        : View(context), roll_(roll), transform_(transform), stroke_(roll, transform.title.in(context), Stroke::Kind::once), which_(roll.selection()) {
        id = "roll.transform_panel";
        if (which_.empty())
            for (const auto& n : roll.notes())
                if (n.start >= roll.frame().firstContent() && n.start < roll.frame().lastContent()) which_.push_back(n.id);
        int y = kTop;
        for (std::size_t i = 0; i < transform.params.size(); ++i) {
            const ParamSpec& spec = transform.params[i];
            const auto& settings = ui.session.settings();
            values_.push_back(spec.isToggle() ? (settings.get<bool>(key(spec), spec.def > 0.5) ? 1.0 : 0.0) : spec.clamp(settings.get<double>(key(spec), spec.def)));
            std::unique_ptr<Control> control;
            if (spec.isToggle()) {
                auto s = std::make_unique<Switch>(ui);
                s->setOn(values_[i] > 0.5);
                s->onToggle = [this, i](bool on) { set(i, on ? 1.0 : 0.0); };
                s->setBounds(kLabel + 10, y + 4, 36, 20);
                control = std::move(s);
            } else if (spec.isChoice()) {
                auto d = std::make_unique<Dropdown>(ui, Dropdown::optionsOf(spec), static_cast<int>(std::lround(values_[i])));
                d->onChange = [this, i](int index) { set(i, index); };
                d->setBounds(kLabel + 8, y + 2, kWidth - kLabel - 22, 24);
                control = std::move(d);
            } else {
                auto s = std::make_unique<Slider>(ui, spec);
                s->showsBubble = false;
                s->setValue(values_[i]);
                s->onChange = [this, i](double value) { set(i, value); };
                s->setBounds(kLabel + 6, y + 4, kWidth - kLabel - 76, 20);
                control = std::move(s);
            }
            control->id = "roll.transform." + spec.id;
            addAndMakeVisible(*control);
            controls_.push_back(std::move(control));
            y += kRow;
        }
        y += 6;
        auto cancel = std::make_unique<Button>(ui, Caption{"Cancel", "取消"}, "", Button::Look::flat);
        auto apply = std::make_unique<Button>(ui, Caption{"Apply", "应用"}, "", Button::Look::primary);
        cancel->id = "roll.transform.cancel";
        apply->id = "roll.transform.apply";
        cancel->onClick = [this] { close(false); };
        apply->onClick = [this] { close(true); };
        cancel->setBounds(kWidth - 12 - 84 - 8 - 72, y, 72, 26);
        apply->setBounds(kWidth - 12 - 84, y, 84, 26);
        addAndMakeVisible(*cancel);
        addAndMakeVisible(*apply);
        controls_.push_back(std::move(cancel));
        controls_.push_back(std::move(apply));
        setSize(kWidth, y + 26 + 8);
        preview();
        stroke_.setKind(Stroke::Kind::drag);            // from now on the notes follow the sliders
    }

    // A click outside means that the result is as wanted; undo is one key away.
    ~TransformPanel() override {
        if (!cancelled_) stroke_.commit();
    }

    void draw(Canvas& c) override {
        c.icon(transform_.icon, 12.0f, 10.0f, 15.0f, theme().accent);
        c.textIn(gfx::fonts::strong, {34.0f, 6.0f, 140.0f, 22.0f}, transform_.title.in(ui), theme().text);
        const std::string count = ui.chinese ? std::to_string(which_.size()) + " 个音符" : std::to_string(which_.size()) + (which_.size() == 1 ? " note" : " notes");
        c.textIn(gfx::fonts::small, {static_cast<float>(kWidth) - 112.0f, 6.0f, 100.0f, 22.0f}, count, theme().textFaint, Align::right);
        float y = static_cast<float>(kTop);
        for (std::size_t i = 0; i < transform_.params.size(); ++i, y += static_cast<float>(kRow)) {
            const ParamSpec& spec = transform_.params[i];
            c.textIn(gfx::fonts::small, {12.0f, y, static_cast<float>(kLabel) - 6.0f, static_cast<float>(kRow)}, ui.tr(spec.name, spec.nameZh), theme().textDim);
            if (!spec.isChoice()) c.textIn(gfx::fonts::small, {static_cast<float>(kWidth) - 70.0f, y, 58.0f, static_cast<float>(kRow)}, spec.format(values_[i], ui.chinese), theme().text, Align::right);
        }
    }

    void tick(double) override {
        if (!focused_ && isShowing()) {
            focused_ = true;
            takeFocus();                                // so that Return and Esc arrive here first
        }
    }

    bool keyPressed(const juce::KeyPress& pressed) override {
        if (pressed == juce::KeyPress::escapeKey || pressed == juce::KeyPress::returnKey) {
            close(pressed == juce::KeyPress::returnKey);
            return true;
        }
        return false;
    }

private:
    std::string key(const ParamSpec& spec) const { return "roll." + transform_.id + "." + spec.id; }

    void set(std::size_t index, double value) {
        values_[index] = value;
        const ParamSpec& spec = transform_.params[index];
        // Whole numbers stay whole and switches are true or false: others read these settings, too.
        ui.session.settings().set(key(spec), spec.isToggle() ? Json(value > 0.5) : spec.integer || spec.isChoice() || spec.unit == "%" ? Json(static_cast<int>(std::lround(value))) : Json(value));
        preview();
        requestFrame();
    }

    void preview() {
        if (which_.empty()) return;
        stroke_.apply([this](MidiContent& m) {
            transform_.run(m, which_, values_, roll_);
            return which_;
        });
    }

    void close(bool keep) {
        if (!keep) {
            cancelled_ = true;
            stroke_.cancel();
        }
        if (ui.overlay != nullptr) ui.overlay->close();         // deletes this view
    }

    Roll& roll_;
    const Transform& transform_;
    Stroke stroke_;
    std::vector<NoteId> which_;
    std::vector<double> values_;
    std::vector<std::unique_ptr<Control>> controls_;
    bool cancelled_ = false, focused_ = false;
};

}  // namespace

void openTransform(Roll& roll, const Transform& transform, View& owner, RectF anchor) {
    if (roll.ui.overlay == nullptr || roll.clip() == nullptr || roll.notes().empty() || roll.stroke != nullptr) return;
    roll.ui.overlay->showPopup(std::make_unique<TransformPanel>(roll.ui, roll, transform), owner, anchor);
}

}  // namespace bitlody::ui::roll
