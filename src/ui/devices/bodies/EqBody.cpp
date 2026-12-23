// The equaliser: the curve with a handle for every band over the live spectrum, and the controls of the band
// that is selected.
#include "devices/effects/EqCurve.h"
#include "engine/Engine.h"
#include "ui/Overlay.h"
#include "ui/controls/Displays.h"
#include "ui/controls/Paint.h"
#include "ui/controls/Scroll.h"
#include "ui/devices/bodies/Bodies.h"
#include "ui/devices/bodies/Common.h"
#include "ui/song/SongMenus.h"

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

struct Band {
    Param on, type, freq, gain, q, slope;
    bool hasGain() const noexcept { return type.choice() <= static_cast<int>(EqType::highShelf); }
    bool hasSlope() const noexcept { return type.choice() == static_cast<int>(EqType::lowCut) || type.choice() == static_cast<int>(EqType::highCut); }
    EqBand shown() const { return {on.on(), static_cast<EqType>(type.choice()), freq.shown(), gain.shown(), q.shown(), 12 << std::clamp(slope.choice(), 0, 2)}; }
};
using Bands = std::array<Band, kEqBands>;

Bands bandsOf(const DeviceLink& link) {
    Bands bands;
    for (int i = 0; i < kEqBands; ++i) {
        const std::string id = "b" + std::to_string(i + 1) + "_";
        bands[static_cast<std::size_t>(i)] = {link.param(id + "on"), link.param(id + "type"), link.param(id + "freq"), link.param(id + "gain"), link.param(id + "q"), link.param(id + "slope")};
    }
    return bands;
}

// Total curve, curve of the selected band, handles.
class EqCurves final : public Picture {
public:
    EqCurves(DeviceLink& link, std::function<void(int)> select) : Picture(link), bands_(bandsOf(link)), select_(std::move(select)) {
        face = false;
        id = "device." + link.id.str() + ".curve";
        hz_.reserve(400);
    }
    void show(int band) {
        selected_ = band;
        seenBand_ = -1;
        requestFrame();
    }

    void tick(double dt) override {
        Picture::tick(dt);
        double most = 0.0;
        for (const auto& b : bands_)
            if (b.on.on() && b.hasGain()) most = std::max(most, std::abs(b.gain.shown()));
        range_.set(most > 13.5 ? 27.0f : 15.0f);
        animate(range_, dt);
        for (int i = 0; i < kEqBands; ++i) {
            auto& g = glow_[static_cast<std::size_t>(i)];
            g.set(i == active() ? 1.0f : 0.0f);
            animate(g, dt);
        }
    }

    void mouseMove(const juce::MouseEvent& e) override {
        const int now = find(mouseX(e), mouseY(e));
        if (now == over_) return;
        over_ = now;
        setMouseCursor(now >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::CrosshairCursor);
        requestFrame();
    }
    void mouseExit(const juce::MouseEvent& e) override {
        over_ = -1;
        Picture::mouseExit(e);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        const int i = find(mouseX(e), mouseY(e));
        if (i >= 0) {
            select_(i);
            over_ = i;
        }
        if (!acceptPress(e)) return;
        requestFrame();
        const RectF plot = plotArea();
        if (i < 0) {
            if (e.getNumberOfClicks() == 2) addBand((mouseX(e) - plot.x) / plot.w, (mouseY(e) - plot.y) / plot.h);
            return;
        }
        Band& b = bands_[static_cast<std::size_t>(i)];
        if (e.getNumberOfClicks() == 2) {
            link_.set(b.on, 0.0);
            return;
        }
        if (e.mods.isAltDown() || e.mods.isCommandDown()) {
            link_.change({{b.gain, 0.0}, {b.q, b.q.spec().def}});
            link_.release();
            return;
        }
        held_ = i;
        const gfx::Point at = placeOf(i, plot);
        grabX_ = mouseX(e) - at.x;
        grabY_ = mouseY(e) - at.y;
        lastX_ = mouseX(e);
        lastY_ = mouseY(e);
        showValue();
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (held_ < 0) return;
        const RectF plot = plotArea();
        Band& b = bands_[static_cast<std::size_t>(held_)];
        const float fine = e.mods.isShiftDown() ? 0.1f : 1.0f;
        double place = 0.0, gain = 0.0;
        if (fine < 1.0f) {
            place = SpectrumDisplay::placeOf(b.freq.value()) + (mouseX(e) - lastX_) / plot.w * fine;
            gain = b.gain.value() - static_cast<double>((mouseY(e) - lastY_) / plot.h * 2.0f * range_.target() * fine);
            const gfx::Point at = placeOf(held_, plot);
            grabX_ = mouseX(e) - at.x;
            grabY_ = mouseY(e) - at.y;
        } else {
            place = (mouseX(e) - grabX_ - plot.x) / plot.w;
            gain = (plot.cy() - (mouseY(e) - grabY_)) / (plot.h / 2.0f) * range_.value();
        }
        if (std::abs(gain) < 0.35) gain = 0.0;              // the middle holds it a little
        lastX_ = mouseX(e);
        lastY_ = mouseY(e);
        DeviceLink::Values values{{b.freq, SpectrumDisplay::hzAt(std::clamp(static_cast<float>(place), 0.0f, 1.0f))}};
        if (b.hasGain()) values.emplace_back(b.gain, gain);
        else values.emplace_back(b.q, b.q.spec().fromNormal(std::clamp(0.5 + gain / (2.0 * range_.target()), 0.0, 1.0)));       // a cut has no gain: up and down is its resonance
        link_.change(values, ui.tr("Band ", "频段 ") + std::to_string(held_ + 1));
        showValue();
    }
    void mouseUp(const juce::MouseEvent& e) override {
        Picture::mouseUp(e);
        if (std::exchange(held_, -1) < 0) return;
        link_.release();
        if (ui.overlay != nullptr) ui.overlay->hideValue();
    }
    std::string hintText() override {
        if (active() < 0) return ui.tr("Double-click adds a band · Drag the dots · ", "双击添加频段 · 拖动圆点调整 · ") + shortcutText("alt") + ui.tr("+wheel for the width", " 加滚轮改带宽");
        const Band& b = bands_[static_cast<std::size_t>(active())];
        return text(b, active()) + ui.tr(" · Drag to change · Shift for fine steps · ", " · 拖动调整 · Shift 微调 · ") + shortcutText("alt") + ui.tr("+wheel for the width · Double-click switches it off", " 加滚轮改带宽 · 双击关闭");
    }

protected:
    bool wheel(const juce::MouseEvent&, float notches) override {
        const int i = active() >= 0 ? active() : selected_;
        if (i < 0) return false;
        const Param& q = bands_[static_cast<std::size_t>(i)].q;
        link_.change({{q, q.spec().fromNormal(std::clamp(q.spec().toNormal(q.value()) + 0.03 * static_cast<double>(notches), 0.0, 1.0))}});
        return true;
    }
    void contextMenu(float x, float y) override {
        if (ui.overlay == nullptr) return;
        const int i = over_;
        std::vector<MenuItem> items;
        DeviceLink* l = &link_;
        if (i < 0) {
            const RectF plot = plotArea();
            items.push_back(item(ui.tr("Add a band here", "在这里添加频段"), "plus", [safe = juce::Component::SafePointer<EqCurves>(this), px = (x - plot.x) / plot.w, py = (y - plot.y) / plot.h] { if (safe != nullptr) safe->addBand(px, py); }));
        } else {
            const Band b = bands_[static_cast<std::size_t>(i)];
            const auto& names = ui.chinese ? b.type.spec().choicesZh : b.type.spec().choices;
            for (std::size_t k = 0; k < names.size(); ++k) {
                items.push_back(item(names[k], {}, [l, b, k] { l->set(b.type, static_cast<double>(k)); }));
                items.back().checked = b.type.choice() == static_cast<int>(k);
            }
            items.push_back(MenuItem::line());
            items.push_back(item(ui.tr("Gain to 0 dB", "增益归零"), "arrow-counter-clockwise", [l, b] { l->set(b.gain, 0.0); }));
            items.back().enabled = b.hasGain() && b.gain.value() != 0.0;
            items.push_back(item(ui.tr("Switch the band off", "关闭频段"), "x", [l, b] { l->set(b.on, 0.0); }));
        }
        ui.overlay->showContextMenu(std::move(items), *this, x, y);
    }

    void drawPicture(Canvas& c, RectF plot) override {
        const Theme& t = theme();
        const bool stale = isStale() || range_.moving() || seenBand_ != selected_;
        if (stale) {
            seenBand_ = selected_;
            hz_.clear();
            for (float x = 0.0f; x <= plot.w + 0.01f; x += 2.0f) hz_.push_back(SpectrumDisplay::hzAt(x / plot.w));
            EqSettings all, one, wanted;
            bool any = false;
            for (std::size_t i = 0; i < bands_.size(); ++i) {
                all.bands[i] = bands_[i].shown();
                wanted.bands[i] = all.bands[i];
                const Band& b = bands_[i];
                const auto take = [&](const Param& p, auto&& put) { if (const auto v = p.proposed()) { put(*v); any = true; } };
                take(b.on, [&](double v) { wanted.bands[i].on = v >= 0.5; });
                take(b.type, [&](double v) { wanted.bands[i].type = static_cast<EqType>(std::lround(v)); });
                take(b.freq, [&](double v) { wanted.bands[i].freq = v; });
                take(b.gain, [&](double v) { wanted.bands[i].gain = v; });
                take(b.q, [&](double v) { wanted.bands[i].q = v; });
            }
            if (selected_ >= 0) one.bands[static_cast<std::size_t>(selected_)] = all.bands[static_cast<std::size_t>(selected_)];
            trace(total_, all, plot);
            trace(single_, one, plot);
            proposed_.clear();
            if (any) trace(proposed_, wanted, plot);
        }
        // Scale: lines for the gain, names at the right end.
        const float step = range_.target() > 20.0f ? 12.0f : 6.0f;
        for (float db = -24.0f; db <= 24.0f; db += step) {
            const float y = yOf(db, plot);
            if (y < plot.y || y > plot.bottom()) continue;
            c.rect({plot.x, y, plot.w, c.hairline()}, t.gridBeat.fade(db == 0.0f ? 1.0f : 0.45f));
            c.text(fonts::tiny, plot.right() - 2.0f, y - 2.0f, (db > 0 ? "+" : "") + std::to_string(static_cast<int>(db)), t.lcdDim.mix(t.textDim, 0.35f), Align::right);
        }
        drawHzGrid(c, t, plot, true);
        if (selected_ >= 0 && bands_[static_cast<std::size_t>(selected_)].on.on()) c.area(single_, yOf(0.0f, plot), t.accent.withAlpha(0.20f), t.accent.withAlpha(0.20f));
        if (!proposed_.empty()) stroke(c, proposed_, t.ai.withAlpha(0.85f), 1.6f);
        stroke(c, total_, t.text, 2.0f);
        // The selected one lies on top.
        for (int pass = 0; pass < 2; ++pass)
            for (int i = 0; i < kEqBands; ++i) {
                if ((i == selected_) != (pass == 1) || !bands_[static_cast<std::size_t>(i)].on.on()) continue;
                const gfx::Point at = placeOf(i, plot);
                drawHandle(c, at.x, at.y, i == selected_ ? t.accent : t.accent.mix(t.lcd, 0.35f), std::max(glow_[static_cast<std::size_t>(i)].value(), i == selected_ ? 0.35f : 0.0f), held_ == i ? 1.0f : 0.0f, std::to_string(i + 1));
            }
    }

private:
    int active() const noexcept { return held_ >= 0 ? held_ : over_; }
    float yOf(double db, RectF plot) const noexcept { return plot.cy() - static_cast<float>(db) / range_.value() * plot.h / 2.0f; }
    void trace(Line& line, const EqSettings& settings, RectF plot) const {
        const auto db = eqResponseDb(settings, hz_, ui.engine().sampleRate());
        line.resize(db.size());
        for (std::size_t i = 0; i < db.size(); ++i) line[i] = {plot.x + 2.0f * static_cast<float>(i), std::clamp(yOf(db[i], plot), plot.y - 20.0f, plot.bottom() + 20.0f)};
    }
    gfx::Point placeOf(int band, RectF plot) const {
        const Band& b = bands_[static_cast<std::size_t>(band)];
        const bool mine = held_ == band;
        const double db = b.hasGain() ? (mine ? b.gain.value() : b.gain.shown()) : (b.q.spec().toNormal(mine ? b.q.value() : b.q.shown()) - 0.5) * 2.0 * range_.target();
        return {plot.x + plot.w * SpectrumDisplay::placeOf(mine ? b.freq.value() : b.freq.shown()), std::clamp(yOf(db, plot), plot.y + 6.0f, plot.bottom() - 6.0f)};
    }
    int find(float x, float y) const {
        int best = -1;
        float nearest = 14.0f;
        for (int i = 0; i < kEqBands; ++i) {
            if (!bands_[static_cast<std::size_t>(i)].on.on()) continue;
            const gfx::Point at = placeOf(i, plotArea());
            const float d = std::hypot(x - at.x, y - at.y) - (i == selected_ ? 2.0f : 0.0f);
            if (d < nearest) {
                nearest = d;
                best = i;
            }
        }
        return best;
    }
    // A free band where the pointer is. At the ends of the spectrum shelves are what people want.
    void addBand(float x, float y) {
        for (int i = 0; i < kEqBands; ++i) {
            const Band& b = bands_[static_cast<std::size_t>(i)];
            if (b.on.on()) continue;
            const double hz = SpectrumDisplay::hzAt(std::clamp(x, 0.0f, 1.0f)), gain = std::clamp(static_cast<double>((0.5f - y) * 2.0f * range_.target()), -24.0, 24.0);
            const EqType type = hz < 45.0 ? EqType::lowShelf : hz > 12000.0 ? EqType::highShelf : EqType::bell;
            link_.change({{b.on, 1.0}, {b.type, static_cast<double>(type)}, {b.freq, hz}, {b.gain, gain}, {b.q, b.q.spec().def}}, ui.tr("Add band", "添加频段"));
            link_.release();
            select_(i);
            sparkle(plotArea().x + plotArea().w * x, plotArea().y + plotArea().h * y, theme().accent);
            return;
        }
        if (ui.overlay != nullptr) ui.overlay->toast(ui.tr("All eight bands are in use", "八个频段都已启用"));
    }
    std::string text(const Band& b, int i) const {
        const auto say = [&](const Param& p) { return p.spec().format(p.value(), ui.chinese); };
        return std::to_string(i + 1) + "  " + say(b.type) + "  " + say(b.freq) + (b.hasGain() ? "  " + say(b.gain) : std::string()) + "  Q " + say(b.q);
    }
    void showValue() {
        if (ui.overlay == nullptr || held_ < 0) return;
        const gfx::Point at = placeOf(held_, plotArea());
        const Band& b = bands_[static_cast<std::size_t>(held_)];
        ui.overlay->showValue(*this, {at.x - 7.0f, at.y - 9.0f, 14.0f, 18.0f}, b.freq.spec().format(b.freq.value(), ui.chinese) + "  " + (b.hasGain() ? b.gain.spec().format(b.gain.value(), ui.chinese) : "Q " + b.q.spec().format(b.q.value(), ui.chinese)));
    }

    Bands bands_;
    std::function<void(int)> select_;
    std::vector<double> hz_;
    Line total_, single_, proposed_;
    Spring range_{15.0f, 0.2f};
    std::array<Spring, kEqBands> glow_{Spring(0, 0.1f), Spring(0, 0.1f), Spring(0, 0.1f), Spring(0, 0.1f), Spring(0, 0.1f), Spring(0, 0.1f), Spring(0, 0.1f), Spring(0, 0.1f)};
    int selected_ = 0, seenBand_ = -1, over_ = -1, held_ = -1;
    float grabX_ = 0.0f, grabY_ = 0.0f, lastX_ = 0.0f, lastY_ = 0.0f;
};

// The eight bands as buttons: a click selects one, the light switches it on.
class BandButtons final : public Control {
public:
    BandButtons(DeviceLink& link, std::function<void(int)> select) : Control(link.ui), link_(link), bands_(bandsOf(link)), select_(std::move(select)) {
        id = "device." + link.id.str() + ".bands";
        setTip({"Bands\nClick to select, click the light or double click to switch on and off", "频段\n点击选中，点小灯或双击开关"});
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
    }
    void show(int band) {
        selected_ = band;
        requestFrame();
    }
    void tick(double dt) override {
        Control::tick(dt);
        for (int i = 0; i < kEqBands; ++i) {
            auto& s = lit_[static_cast<std::size_t>(i)];
            s.set(bands_[static_cast<std::size_t>(i)].on.on() ? 1.0f : 0.0f);
            animate(s, dt);
        }
    }
    void mouseMove(const juce::MouseEvent& e) override {
        const int now = static_cast<int>(mouseX(e) / (area().w / kEqBands));
        if (now != over_) requestFrame();
        over_ = now;
    }
    void mouseDown(const juce::MouseEvent& e) override {
        const float w = area().w / kEqBands;
        const int i = std::clamp(static_cast<int>(mouseX(e) / w), 0, kEqBands - 1);
        if (!acceptPress(e)) return;
        const bool onLight = mouseX(e) - static_cast<float>(i) * w < 15.0f;
        startRipple(mouseX(e), mouseY(e));
        const Param& on = bands_[static_cast<std::size_t>(i)].on;
        if (onLight || e.getNumberOfClicks() == 2) link_.set(on, on.on() ? 0.0 : 1.0);
        select_(i);
    }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        const float w = area().w / kEqBands;
        for (int i = 0; i < kEqBands; ++i) {
            const RectF r{static_cast<float>(i) * w + 1.0f, 0.0f, w - 2.0f, area().h};
            const float lit = lit_[static_cast<std::size_t>(i)];
            const bool chosen = i == selected_, over = isHovered() && i == over_;
            c.box(r, chosen ? t.raised.lighter(0.04f) : t.panel.mix(t.raised, over ? 0.7f : 0.25f), t.controlRadius);
            if (chosen) c.box({r.x + 3.0f, r.bottom() - 2.0f, r.w - 6.0f, 2.0f}, t.accent, 1.0f);
            paint::led(c, t, r.x + 8.0f, r.cy(), 2.6f, t.good, lit);
            c.textIn(fonts::small, {r.x + 13.0f, r.y, r.w - 15.0f, r.h}, std::to_string(i + 1), t.textFaint.mix(t.text, lit), Align::center);
        }
        drawRipple(c, area(), t.controlRadius, t.text);
    }

private:
    DeviceLink& link_;
    const Bands bands_;
    std::function<void(int)> select_;
    std::array<Spring, kEqBands> lit_{Spring(0, 0.1f), Spring(0, 0.1f), Spring(0, 0.1f), Spring(0, 0.1f), Spring(0, 0.1f), Spring(0, 0.1f), Spring(0, 0.1f), Spring(0, 0.1f)};
    int selected_ = 0, over_ = -1;
};

class EqBody final : public DeviceBody {
public:
    explicit EqBody(DeviceLink& link)
        : DeviceBody(link), bands_(bandsOf(link)), screen_(link.ui), spectrum_(link.ui, nullptr, SpectrumDisplay::Style::curve, link.tint), curves_(link, [this](int i) { select(i); }), buttons_(link, [this](int i) { select(i); }),
          output_(link, link.param("output")), autoGain_(link, link.param("auto_gain"), {"Auto", "自动"}) {
        spectrum_.face = false;
        spectrum_.setInterceptsMouseClicks(false, false);
        for (View* v : {static_cast<View*>(&screen_), static_cast<View*>(&spectrum_), static_cast<View*>(&curves_), static_cast<View*>(&buttons_), static_cast<View*>(&output_), static_cast<View*>(&autoGain_)}) addAndMakeVisible(*v);
        int first = 0;
        for (int i = kEqBands; i-- > 0;)
            if (bands_[static_cast<std::size_t>(i)].on.on()) first = i;
        select(first);
    }
    float widthFor(float height) override { return std::clamp(height * 1.55f, 420.0f, 640.0f); }

    void tick(double dt) override {
        DeviceBody::tick(dt);
        const ScopeBuffer* now = link_.visuals() != nullptr ? &link_.visuals()->output : nullptr;
        if (std::exchange(source_, now) != now) spectrum_.setSource(now);
        spectrum_.setSampleRate(ui.engine().sampleRate());
    }
    void resized() override {
        const int w = getWidth(), h = getHeight(), row = std::min(52, h / 3), chips = h > 150 ? 22 : 0;
        const int screen = std::max(20, h - row - chips - (chips > 0 ? 9 : 4));
        screen_.setBounds(0, 0, w, screen);
        spectrum_.setBounds(screen_.getBounds());
        curves_.setBounds(screen_.getBounds());
        buttons_.setVisible(chips > 0);
        const int side = 100;
        buttons_.setBounds(0, screen + 5, w - side - 6, chips);
        controls_ = {0, h - row, w - side - 6, row};
        for (auto& r : rows_)
            if (r != nullptr) r->setBounds(controls_);
        output_.setBounds(w - side, h - row, side / 2, row);
        autoGain_.setBounds(w - side / 2, h - row, side / 2, row);
    }
    void draw(Canvas& c) override {
        const float x = static_cast<float>(output_.getX()) - 4.0f;
        c.rect({x, static_cast<float>(buttons_.isVisible() ? buttons_.getY() : output_.getY()), c.hairline(), static_cast<float>(getHeight() - (buttons_.isVisible() ? buttons_.getY() : output_.getY()))}, theme().lineSoft);
        if (buttons_.isVisible()) c.textIn(fonts::small, {x + 6.0f, static_cast<float>(buttons_.getY()), 100.0f, 22.0f}, ui.tr("Output", "输出"), theme().textDim);
    }

private:
    class Screen final : public View {
    public:
        using View::View;
        void draw(Canvas& c) override { drawScreen(c, theme(), area()); }
    };
    // The controls of one band. Made when it is selected for the first time.
    class Row final : public View {
    public:
        Row(DeviceLink& link, const Band& b)
            : View(link.ui), band_(b), type_(link, b.type), freq_(link, b.freq), gain_(link, b.gain), q_(link, b.q, {"Q", "Q 值"}), slope_(link, b.slope, {{"12"}, {"24"}, {"48"}}, {"dB / octave", "dB / 八度"}) {
            setInterceptsMouseClicks(false, true);
            for (View* v : {static_cast<View*>(&type_), static_cast<View*>(&freq_), static_cast<View*>(&gain_), static_cast<View*>(&q_), static_cast<View*>(&slope_)}) addAndMakeVisible(*v);
        }
        void resized() override {
            const int w = getWidth(), h = getHeight(), knob = std::min(58, w / 6);
            type_.setBounds(0, 0, w - 3 * knob - 104, h);
            freq_.setBounds(w - 3 * knob - 104, 0, knob, h);
            gain_.setBounds(w - 2 * knob - 104, 0, knob, h);
            q_.setBounds(w - knob - 104, 0, knob, h);
            slope_.setBounds(w - 102, 0, 100, h);
        }
        void tick(double) override {
            const float on = band_.on.on() ? 1.0f : 0.45f;
            type_.opacity = freq_.opacity = on;
            gain_.opacity = band_.hasGain() ? on : 0.3f;
            q_.opacity = on;
            slope_.opacity = band_.hasSlope() ? on : 0.3f;
        }

    private:
        const Band band_;
        ParamChoice type_;
        ParamKnob freq_, gain_, q_;
        ParamSegments slope_;
    };

    void select(int band) {
        curves_.show(band);
        buttons_.show(band);
        auto& row = rows_[static_cast<std::size_t>(band)];
        if (row == nullptr) {
            row = std::make_unique<Row>(link_, bands_[static_cast<std::size_t>(band)]);
            addAndMakeVisible(*row);
            row->setBounds(controls_);
        }
        for (std::size_t i = 0; i < rows_.size(); ++i)
            if (rows_[i] != nullptr) rows_[i]->setVisible(static_cast<int>(i) == band);
        requestFrame();
    }

    const Bands bands_;
    const ScopeBuffer* source_ = nullptr;
    Screen screen_;
    SpectrumDisplay spectrum_;
    EqCurves curves_;
    BandButtons buttons_;
    ParamKnob output_;
    ParamSwitch autoGain_;
    std::array<std::unique_ptr<Row>, kEqBands> rows_;
    juce::Rectangle<int> controls_;
};

}  // namespace

Body eq(DeviceLink& link) { return std::make_unique<EqBody>(link); }

}  // namespace bitlody::ui::bodies
