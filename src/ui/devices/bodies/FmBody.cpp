// The FM synth: which operator bends which, as a picture to click on, and the settings of the operator that is
// selected in it.
#include "devices/chip/FmVoice.h"
#include "ui/Overlay.h"
#include "ui/controls/Choice.h"
#include "ui/controls/Paint.h"
#include "ui/devices/bodies/Bodies.h"
#include "ui/devices/bodies/Common.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::bodies {

namespace {

namespace fonts = gfx::fonts;
constexpr int kOps = chip::kOperators;

std::string opId(int op, const char* what) { return "op" + std::to_string(op + 1) + "_" + what; }

// The four operators with the lines between them. Sound flows to the right.
class AlgorithmPicture final : public Picture {
public:
    AlgorithmPicture(DeviceLink& link, std::function<void(int)> select) : Picture(link), select_(std::move(select)), algorithm_(link.param("algorithm")), feedback_(link.param("feedback")) {
        for (int k = 0; k < kOps; ++k) {
            const auto i = static_cast<std::size_t>(k);
            ops_[i] = {link.param(opId(k, "level")), link.param(opId(k, "ratio")), link.param(opId(k, "fine")), link.param(opId(k, "fixed")), link.param(opId(k, "freq"))};
        }
        setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
        setTip({"Algorithm\nClick an operator to see its settings, drag it up or down to change its level", "算法\n点击运算器查看设置，上下拖动改变电平"});
    }
    void show(int op) {
        selected_ = op;
        requestFrame();
    }

    void tick(double dt) override {
        Picture::tick(dt);
        for (int k = 0; k < kOps; ++k) {
            const auto i = static_cast<std::size_t>(k);
            const Place to = kPlaces[static_cast<std::size_t>(algorithm_.choice())][i];
            if (!placed_) {
                x_[i].snap(to.x);
                y_[i].snap(to.y);
            }
            x_[i].set(to.x);
            y_[i].set(to.y);
            animate(x_[i], dt);
            animate(y_[i], dt);
            glow_[i].set(over_ == k ? 1.0f : 0.0f);
            animate(glow_[i], dt);
        }
        placed_ = true;
    }
    void mouseMove(const juce::MouseEvent& e) override {
        const int now = opAt(mouseX(e), mouseY(e));
        if (now == over_) return;
        over_ = now;
        setMouseCursor(now >= 0 ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
        requestFrame();
    }
    void mouseExit(const juce::MouseEvent& e) override {
        over_ = -1;
        Picture::mouseExit(e);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        if (!acceptPress(e)) return;
        held_ = opAt(mouseX(e), mouseY(e));
        if (held_ < 0) return;
        select_(held_);
        const Param& level = ops_[static_cast<std::size_t>(held_)].level;
        if (e.getNumberOfClicks() == 2) {
            link_.set(level, level.spec().def);
            held_ = -1;
            return;
        }
        start_ = level.value();
        from_ = mouseY(e);
        showLevel();
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (held_ < 0) return;
        const float moved = from_ - mouseY(e);
        if (!moving_ && std::abs(moved) < 3.0f) return;
        moving_ = true;
        link_.change({{ops_[static_cast<std::size_t>(held_)].level, start_ + static_cast<double>(moved) * (e.mods.isShiftDown() ? 0.05 : 0.6)}});
        showLevel();
    }
    void mouseUp(const juce::MouseEvent& e) override {
        Picture::mouseUp(e);
        if (held_ >= 0 && moving_) link_.release();
        if (held_ >= 0 && ui.overlay != nullptr) ui.overlay->hideValue();
        held_ = -1;
        moving_ = false;
    }
    std::string hintText() override {
        if (over_ < 0) return Picture::hintText();
        const auto& op = ops_[static_cast<std::size_t>(over_)];
        return ui.tr("Operator ", "运算器 ") + std::to_string(over_ + 1) + "   " + ui.tr("level ", "电平 ") + op.level.spec().format(op.level.value()) + ui.tr("   ·   Click to select, drag up or down for the level", "   ·   点击选中，上下拖动改变电平");
    }

protected:
    void drawPicture(Canvas& c, RectF plot) override {
        const Theme& t = theme();
        const auto& algorithm = chip::kFmAlgorithms[static_cast<std::size_t>(algorithm_.choice())];
        const float bus = plot.right() - 7.0f;
        std::vector<gfx::Point>& line = line_;
        const auto wire = [&](float x0, float y0, float x1, float y1, float strength) {
            line.clear();
            constexpr int n = 14;
            for (int i = 0; i <= n; ++i) {
                const float u = static_cast<float>(i) / n, s = u * u * (3.0f - 2.0f * u);
                line.push_back({x0 + (x1 - x0) * u, y0 + (y1 - y0) * s});
            }
            c.polyline(line, t.textFaint.mix(ink(), 0.35f + 0.65f * strength).withAlpha(0.45f + 0.55f * strength), 1.4f + 1.2f * strength);
        };
        for (int k = 0; k < kOps; ++k) {
            const RectF b = box(k, plot);
            for (int m = 0; m < kOps; ++m)
                if ((algorithm.modulators[static_cast<std::size_t>(k)] >> m & 1) != 0) {
                    const RectF from = box(m, plot);
                    wire(from.right(), from.cy(), b.x, b.cy(), loud(m));
                }
            if ((algorithm.carriers >> k & 1) != 0) wire(b.right(), b.cy(), bus, b.cy(), loud(k));
        }
        c.box({bus - 1.0f, box(topCarrier(algorithm), plot).cy() - 1.0f, 2.5f, std::max(3.0f, box(kOps - 1, plot).cy() - box(topCarrier(algorithm), plot).cy() + 2.0f)}, ink().withAlpha(0.55f), 1.2f);
        // Operator 1 may bend itself.
        if (const auto amount = static_cast<float>(feedback_.shown() / 100.0); amount > 0.01f) {
            const RectF b = box(0, plot);
            line = {{b.right() - 6.0f, b.y}, {b.right() - 6.0f, b.y - 5.5f}, {b.x + 6.0f, b.y - 5.5f}, {b.x + 6.0f, b.y - 1.5f}};
            c.polyline(line, ink().withAlpha(0.35f + 0.65f * amount), 1.2f + 1.2f * amount);
        }
        for (int k = 0; k < kOps; ++k) {
            const auto i = static_cast<std::size_t>(k);
            const RectF b = box(k, plot);
            const bool carrier = (algorithm.carriers >> k & 1) != 0;
            const float amount = static_cast<float>(ops_[i].level.shown() / 100.0), lit = loud(k), h = glow_[i];
            const Color base = carrier ? ink() : t.raisedHover.lighter(0.10f);
            if (lit > 0.03f) c.glow(b, 5.0f, 9.0f, ink().withAlpha(0.45f * lit * t.glow));
            c.box(b, t.panel.mix(t.raised, 0.5f + 0.5f * h), 5.0f);
            {
                const gfx::ScopedClip fill(c, {b.x, b.bottom() - b.h * amount, b.w, b.h * amount});
                c.box(b, base.withAlpha(carrier ? 0.55f + 0.45f * lit : 0.8f).mix(ink(), carrier ? 0.0f : 0.7f * lit), 5.0f);
            }
            c.outline(b, selected_ == k ? t.accent : (carrier ? ink() : t.textFaint).withAlpha(0.45f + 0.4f * h), 5.0f, selected_ == k ? 1.6f : 1.0f);
            const Color text = t.text;
            c.textIn(fonts::strong, {b.x + 5.0f, b.y, 10.0f, b.h}, std::to_string(k + 1), text);
            c.textIn(fonts::tiny, {b.x + 14.0f, b.y, b.w - 18.0f, b.h}, pitchText(k), text.withAlpha(0.85f), Align::right);
        }
    }
    RectF plotArea() const override { return area().inset(10.0f, 9.0f); }

private:
    struct Op { Param level, ratio, fine, fixed, hz; };
    struct Place { float x, y; };                       // 0..1; x: the later in the chain the further to the right
    static constexpr float kL = 0.0f, kM = 0.31f, kR = 0.62f, kE = 0.93f;
    static constexpr std::array<std::array<Place, kOps>, 8> kPlaces = {{
        {{{kL, 0.5f}, {kM, 0.5f}, {kR, 0.5f}, {kE, 0.5f}}},
        {{{kM, 0.14f}, {kM, 0.86f}, {kR, 0.5f}, {kE, 0.5f}}},
        {{{kR, 0.14f}, {kM, 0.86f}, {kR, 0.86f}, {kE, 0.5f}}},
        {{{kM, 0.14f}, {kR, 0.14f}, {kR, 0.86f}, {kE, 0.5f}}},
        {{{kR, 0.14f}, {kE, 0.14f}, {kR, 0.86f}, {kE, 0.86f}}},
        {{{kR, 0.5f}, {kE, 0.0f}, {kE, 0.5f}, {kE, 1.0f}}},
        {{{kR, 0.0f}, {kE, 0.0f}, {kE, 0.5f}, {kE, 1.0f}}},
        {{{kL, 0.5f}, {kM, 0.5f}, {kR, 0.5f}, {kE, 0.5f}}},
    }};

    RectF box(int op, RectF plot) const noexcept {
        const auto i = static_cast<std::size_t>(op);
        const float w = std::min(50.0f, (plot.w - 20.0f) * 0.235f), h = std::clamp(plot.h * 0.28f, 17.0f, 28.0f);
        float x = plot.x + (plot.w - 16.0f - w) * (x_[i] / kE), y = plot.y + 5.0f + (plot.h - 5.0f - h) * y_[i];
        if (algorithm_.choice() == 7) y += (static_cast<float>(op) - 1.5f) * std::min(h + 3.0f, (plot.h - h) / 3.2f);      // all four side by side: like stairs, so that each has a line of its own
        return {x, y, w, h};
    }
    static int topCarrier(const chip::FmAlgorithm& a) noexcept {
        for (int k = 0; k < kOps; ++k)
            if ((a.carriers >> k & 1) != 0) return k;
        return 0;
    }
    int opAt(float x, float y) const noexcept {
        for (int k = 0; k < kOps; ++k)
            if (box(k, plotArea()).inset(-3.0f).contains(x, y)) return k;
        return -1;
    }
    float loud(int op) const noexcept { return link_.isActive() ? std::clamp(link_.visual(op), 0.0f, 1.0f) : 0.0f; }
    std::string pitchText(int op) const {
        const auto& o = ops_[static_cast<std::size_t>(op)];
        if (o.fixed.on()) return shortHz(o.hz.live());
        const double ratio = juce::String(o.ratio.spec().choices[static_cast<std::size_t>(o.ratio.choice())]).getDoubleValue() * (1.0 + o.fine.live());
        return "×" + juce::String(ratio, std::abs(ratio - std::round(ratio)) < 0.005 ? 0 : 2).toStdString();
    }
    void showLevel() {
        if (ui.overlay == nullptr || held_ < 0) return;
        const Param& level = ops_[static_cast<std::size_t>(held_)].level;
        ui.overlay->showValue(*this, box(held_, plotArea()), level.spec().format(level.value()));
    }

    std::function<void(int)> select_;
    const Param algorithm_, feedback_;
    std::array<Op, kOps> ops_;
    std::array<Spring, kOps> x_{Spring(0, 0.2f, 0.85f), Spring(0, 0.2f, 0.85f), Spring(0, 0.2f, 0.85f), Spring(0, 0.2f, 0.85f)}, y_ = x_, glow_{Spring(0, 0.1f), Spring(0, 0.1f), Spring(0, 0.1f), Spring(0, 0.1f)};
    bool placed_ = false, moving_ = false;
    int selected_ = 0, over_ = -1, held_ = -1;
    double start_ = 0.0;
    float from_ = 0.0f;
    Line line_;
};

class FmBody final : public DeviceBody {
public:
    explicit FmBody(DeviceLink& link) : DeviceBody(link), tabs_(link.ui, {{"1", {}, {"1"}}, {"2", {}, {"2"}}, {"3", {}, {"3"}}, {"4", {}, {"4"}}}) {
        DeviceLink* l = &link;
        auto& algorithm = section({"Algorithm", "算法"}, 10);
        auto picture = std::make_unique<AlgorithmPicture>(link, [this](int op) { select(op); });
        picture_ = picture.get();
        algorithm.picture(std::move(picture), {84.0f, 128.0f, 220.0f});
        algorithm.titleView(std::make_unique<ParamTitleChoice>(link, link.param("algorithm")), 150);
        algorithm.knob("feedback");
        for (int k = 0; k < kOps; ++k) {
            const auto n = std::to_string(k + 1);
            algorithm.knob(opId(k, "level"), {"Level " + n, "电平 " + n});
        }
        auto& lfo = section({"LFO", "LFO"}, 10);
        lfo.choice("lfo_wave", 4);
        for (const char* p : {"lfo_rate", "lfo_delay", "lfo_pitch", "lfo_amp"}) lfo.knob(p);

        for (int k = 0; k < kOps; ++k) {
            auto& s = k == 0 ? section({"Operator", "运算器"}, 8) : alternative(*ops_[0], {"Operator", "运算器"}, 8);
            ops_[static_cast<std::size_t>(k)] = &s;
            auto envelope = std::make_unique<EnvelopePicture>(link, "op" + std::to_string(k + 1) + "_");
            envelope->level = [l, k] { return l->isActive() ? l->visual(k) : 0.0f; };
            s.picture(std::move(envelope), {52.0f, 92.0f, 170.0f});
            const Param fixed = link.param(opId(k, "fixed"));
            for (const char* p : {"attack", "decay", "sustain", "release"}) s.knob(opId(k, p));
            s.choice(opId(k, "wave"), 4);
            s.knob(opId(k, "level"));
            s.knob(opId(k, "velocity"));
            s.knob(opId(k, "ratio"));
            s.usedWhile([fixed] { return !fixed.on(); });
            s.knob(opId(k, "fine"));
            s.usedWhile([fixed] { return !fixed.on(); });
            s.knob(opId(k, "detune"));
            s.toggle(opId(k, "tremolo"));
            s.toggle(opId(k, "fixed"), {"Fixed", "定频"});
            s.knob(opId(k, "freq"));
            s.usedWhile([fixed] { return fixed.on(); });
            s.knob(opId(k, "level_scale"), {"Key level", "电平键位"});
            s.knob(opId(k, "rate_scale"), {"Key rate", "速率键位"});
        }
        tabs_.onChange = [this](int i) { select(i); };
        tabs_.setTip({"The operator to edit", "要编辑的运算器"});
        addAndMakeVisible(tabs_);

        auto& pitch = section({"Pitch", "音高"}, 6);
        for (const char* p : {"octave", "tune", "bend_range", "glide", "sweep", "sweep_time"}) pitch.knob(p);
        auto& output = section({"Voice and output", "声部与输出"}, 6);
        output.choice("mode", 4);
        output.knob("spread");
        output.choice("dac", 4);
        output.knob("volume");
        select(0);
    }
    void resized() override {
        DeviceBody::resized();
        const auto b = ops_[0]->getBounds();
        tabs_.setBounds(b.getRight() - 108, b.getY() + 2, 102, 18);
        tabs_.toFront(false);
    }

private:
    void select(int op) {
        tabs_.setIndex(op);
        picture_->show(op);
        for (int k = 0; k < kOps; ++k) ops_[static_cast<std::size_t>(k)]->setVisible(k == op);
        requestFrame();
    }
    std::array<Section*, kOps> ops_{};
    AlgorithmPicture* picture_ = nullptr;
    Segmented tabs_;
};

}  // namespace

Body fm(DeviceLink& link) { return std::make_unique<FmBody>(link); }

}  // namespace bitlody::ui::bodies
