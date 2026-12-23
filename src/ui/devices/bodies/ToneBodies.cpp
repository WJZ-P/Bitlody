// Filter, saturator, bit crusher and lo-fi.
#include "devices/effects/EffectCurves.h"
#include "engine/Engine.h"
#include "ui/Overlay.h"
#include "ui/controls/Displays.h"
#include "ui/devices/bodies/Bodies.h"
#include "ui/devices/bodies/Common.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <utility>
#include <vector>

namespace bitlody::ui::bodies {

namespace {

// ------------------------------------------------------------------------------------------ filter
// Response with cutoff and resonance as a handle. The bright line is the filter as it moves right now.
class FilterPicture final : public HandlePicture {
public:
    explicit FilterPicture(DeviceLink& link)
        : HandlePicture(link), mode_(link.param("mode")), slope_(link.param("slope")), cutoff_(link.param("cutoff")), resonance_(link.param("resonance")), depth_(link.param("lfo_depth")), envelope_(link.param("envelope")) {
        handleReach = 18.0f;
        setTip({"Filter\nDrag the dot: sideways the cutoff, up and down the resonance", "滤波\n拖动圆点：左右是截止频率，上下是共振"});
    }

protected:
    void drawPicture(Canvas& c, RectF plot) override {
        const Theme& t = theme();
        const double rate = ui.engine().sampleRate();
        const auto response = [&](double cutoff) {
            return [this, rate, cutoff](float x) { return place(filterResponseDb(static_cast<FilterMode>(mode_.choice()), slope_.choice() == 1, cutoff, resonance_.shown(), SpectrumDisplay::hzAt(x), rate)); };
        };
        if (isStale()) sample(line_, plot, response(cutoff_.shown()), 2.0f);
        const bool moves = depth_.live() != 0.0 || envelope_.live() != 0.0, live = moves && link_.isActive() && link_.visual(0) > 10.0f;
        drawHzGrid(c, t, plot, true);
        c.rect({plot.x, plot.bottom() - plot.h * place(0.0), plot.w, c.hairline()}, t.gridBeat.fade(0.7f));
        if (moves) {
            // How far it can wander.
            const auto range = [&](double semitones) { return SpectrumDisplay::placeOf(cutoff_.shown() * std::exp2(semitones / 12.0)); };
            const float from = std::clamp(range(-depth_.shown() + std::min(0.0, envelope_.shown())), 0.0f, 1.0f), to = std::clamp(range(depth_.shown() + std::max(0.0, envelope_.shown())), 0.0f, 1.0f);
            c.rect({plot.x + plot.w * from, plot.y, plot.w * (to - from), plot.h}, ink().withAlpha(0.07f));
        }
        if (live) {
            for (int side = 0; side < 2; ++side) {
                const float hz = link_.visual(side);
                if (side == 1 && std::abs(hz / link_.visual(0) - 1.0f) < 0.004f) break;           // both the same
                sample(live_, plot, response(hz), 3.0f);
                drawCurve(c, plot, live_, ink().withAlpha(side == 0 ? 1.0f : 0.55f), 0.0f, side == 0 ? 0.26f : 0.0f);
            }
            c.polyline(line_, t.textFaint.withAlpha(0.7f), 1.1f);
        } else {
            drawCurve(c, plot, line_, ink(), 0.0f, 0.28f);
        }
        drawHandles(c, plot);
    }
    void layHandles(std::vector<Handle>& all) override { all.push_back({SpectrumDisplay::placeOf(cutoff_.shown()), 0.50f + 0.42f * resonance_.place(), {cutoff_, resonance_}, {"Cutoff and resonance", "截止与共振"}}); }
    void moveHandle(int, float x, float y) override { link_.change({{cutoff_, SpectrumDisplay::hzAt(x)}, {resonance_, resonance_.spec().fromNormal(std::clamp((y - 0.50f) / 0.42f, 0.0f, 1.0f))}}, ui.tr("Cutoff and resonance", "截止与共振")); }
    RectF plotArea() const override { return area().inset(1.0f, 2.0f); }

private:
    static float place(double db) noexcept { return std::clamp(static_cast<float>((db + 36.0) / 66.0), -0.15f, 1.1f); }       // leaves the picture at the bottom
    const Param mode_, slope_, cutoff_, resonance_, depth_, envelope_;
    Line line_, live_;
};

// --------------------------------------------------------------------------------------- saturator
// Every level in against what comes out. The part that the sound uses right now is bright.
class ShaperPicture final : public Picture {
public:
    explicit ShaperPicture(DeviceLink& link) : Picture(link), type_(link.param("type")), drive_(link.param("drive")), mix_(link.param("mix")) {
        setTip({"Curve\nLevel in from left to right, level out upwards. The dots show how far the sound goes", "失真曲线\n横轴输入，纵轴输出，圆点是声音此刻到达的位置"});
    }
    float shape(float x) const noexcept {
        const auto curve = saturatorCurve(static_cast<SaturatorType>(type_.choice()), drive_.shown());
        const auto mix = static_cast<float>(mix_.shown() / 100.0);
        return x + (saturate(curve, x) - x) * mix;
    }

protected:
    void drawPicture(Canvas& c, RectF plot) override {
        const Theme& t = theme();
        if (isStale()) sample(line_, plot, [this](float x) { return 0.5f + 0.5f * shape(2.0f * x - 1.0f); }, 1.0f);
        drawGrid(c, plot, 4, 4);
        c.line(plot.x, plot.bottom(), plot.right(), plot.y, t.gridBeat, 1.0f);
        if (link_.isActive()) level_ = std::max(link_.visual(0), level_ * 0.94f);
        else level_ *= 0.9f;
        const float used = std::clamp(level_, 0.0f, 1.0f);
        if (used > 0.01f) c.rect({plot.cx() - plot.w * 0.5f * used, plot.y, plot.w * used, plot.h}, ink().withAlpha(0.10f));
        drawCurve(c, plot, line_, ink(), 0.5f, 0.16f, 2.0f);
        if (used <= 0.01f) return;
        requestFrame();
        for (const float x : {-used, used}) drawDot(c, plot.cx() + plot.w * 0.5f * x, plot.cy() - plot.h * 0.5f * std::clamp(shape(x), -1.0f, 1.0f), ink(), 3.0f);
    }

private:
    const Param type_, drive_, mix_;
    float level_ = 0.0f;
    Line line_;
};

// ----------------------------------------------------------------------------------------- crusher
// A sine the way the converter plays it.
class CrusherPicture final : public Picture {
public:
    explicit CrusherPicture(DeviceLink& link)
        : Picture(link), converter_(link.param("converter")), bits_(link.param("bits")), rate_(link.param("rate")), playback_(link.param("playback")), jitter_(link.param("jitter")) {
        setTip({"A plain tone after the converter\nSteps up and down are the bits, steps sideways the sample rate", "一个纯音经过转换器之后\n纵向台阶来自位数，横向台阶来自采样率"});
    }

protected:
    void drawPicture(Canvas& c, RectF plot) override {
        if (isStale()) {
            sample(clean_, plot, [](float x) { return 0.5f + 0.42f * tone(x); }, 2.0f);
            convert(plot);
        }
        drawGrid(c, plot, 4, 4);
        c.polyline(clean_, theme().textFaint.withAlpha(0.7f), 1.0f);
        fillTo(c, line_, plot.cy(), ink().withAlpha(0.20f));
        c.polyline(line_, ink(), 1.6f);
        note(c, plot, rate_.spec().format(rate_.shown(), ui.chinese) + "  " + bits_.spec().format(std::round(bits_.shown() * 10.0) / 10.0, ui.chinese) + ui.tr(" bit", " 比特"), Align::right);
    }

private:
    static float tone(float x) noexcept { return std::sin(2.0f * std::numbers::pi_v<float> * 1.5f * x); }

    void convert(RectF plot) {
        const int kind = converter_.choice();
        const float bits = kind == 3 ? 1.0f : kind == 2 ? std::min(7.0f, static_cast<float>(bits_.shown())) : static_cast<float>(bits_.shown()), steps = std::exp2(bits - 1.0f);
        const bool through = rate_.place() > 0.995f, exact = bits > 15.99f;
        const int count = through ? static_cast<int>(plot.w) : std::clamp(static_cast<int>(std::exp2(2.8f + 4.4f * rate_.place())), 6, static_cast<int>(plot.w));
        std::vector<float> held(static_cast<std::size_t>(count) + 4);
        float level = 0.0f;
        for (int k = 0; k < static_cast<int>(held.size()); ++k) {
            const float wobble = 0.8f * static_cast<float>(jitter_.shown() / 100.0) * (2.0f * hashUnit(static_cast<std::uint64_t>(k), 11) - 1.0f);
            const float x = tone((static_cast<float>(k - 2) + wobble) / static_cast<float>(count));
            float y = x;
            switch (kind) {
                case 0: if (!exact) y = std::round(x * steps) / steps; break;
                case 1:
                    if (!exact) {
                        const float loud = std::log(1.0f + 255.0f * std::abs(x)) * 0.18033688f;
                        y = std::copysign((std::exp(std::round(loud * steps) / (steps * 0.18033688f)) - 1.0f) / 255.0f, x);
                    }
                    break;
                case 2:
                    if (std::abs(x - level) >= 0.5f / steps) level += std::copysign(1.0f / steps, x - level);
                    y = level;
                    break;
                default: y = x >= 0.0f ? 0.9f : -0.9f; break;
            }
            held[static_cast<std::size_t>(k)] = y;
        }
        line_.clear();
        const auto at = [&](float x, float y) { line_.push_back({plot.x + plot.w * x, plot.cy() - plot.h * 0.42f * y}); };
        const int smooth = playback_.choice();
        for (int k = 0; k < count; ++k) {
            const float* h = held.data() + k;                                   // four samples, the last two around this step
            const float x0 = static_cast<float>(k) / static_cast<float>(count), x1 = static_cast<float>(k + 1) / static_cast<float>(count);
            if (smooth == 0) {
                at(x0, h[2]);
                at(x1, h[2]);
            } else {
                const int parts = smooth == 1 ? 1 : std::max(1, static_cast<int>(plot.w / static_cast<float>(count) / 2.0f));
                for (int i = 0; i < parts; ++i) {
                    const float u = static_cast<float>(i) / static_cast<float>(parts), v = 1.0f - u, u2 = u * u;
                    const float y = smooth == 1 ? h[2] : (v * v * v * h[1] + (3.0f * u2 * u - 6.0f * u2 + 4.0f) * h[2] + (-3.0f * u2 * u + 3.0f * u2 + 3.0f * u + 1.0f) * h[3] + u2 * u * h[4 < static_cast<int>(held.size()) - k ? 4 : 3]) / 6.0f;
                    at(x0 + (x1 - x0) * u, y);
                }
            }
        }
    }
    const Param converter_, bits_, rate_, playback_, jitter_;
    Line clean_, line_;
};

// ------------------------------------------------------------------------------------------- lo-fi
// A tape machine: the reels turn with the speed of the tape, and the line below shows how it wavers.
class TapePicture final : public Picture {
public:
    explicit TapePicture(DeviceLink& link) : Picture(link), age_(link.param("age")), noise_(link.param("noise")), crackle_(link.param("crackle")) {
        setTip({"Tape\nThe line shows how the speed wavers, the dust crackles", "磁带\n下方曲线是转速的抖动，灰尘是爆豆声"});
    }
    void tick(double dt) override {
        Picture::tick(dt);
        const bool runs = link_.isActive();
        speed_.set(runs ? 1.0f : 0.0f);
        if (speed_.step(dt)) requestFrame();
        if (speed_.value() < 0.002f) return;
        const float off = runs ? link_.visual(0) : 0.0f;
        turn_ = std::fmod(turn_ + dt * 150.0 * static_cast<double>(speed_.value()) * (1.0 + static_cast<double>(off) * 0.12), 360.0);
        waited_ += dt;
        for (; waited_ >= 1.0 / 60.0; waited_ = waited_ > 0.2 ? 0.0 : waited_ - 1.0 / 60.0) wobble_.push(off);
        if (runs && link_.visual(1) > 0.5f) specks_[static_cast<std::size_t>(next_++ % static_cast<int>(specks_.size()))] = {hashUnit(static_cast<std::uint64_t>(next_), 1), hashUnit(static_cast<std::uint64_t>(next_), 2), 1.0f};
        for (auto& s : specks_) s.light = std::max(0.0f, s.light - static_cast<float>(dt) * 3.0f);
        requestFrame();
    }

protected:
    void drawPicture(Canvas& c, RectF plot) override {
        const Theme& t = theme();
        const float strip = std::min(34.0f, plot.h * 0.28f), high = plot.h - strip - 4.0f, r = std::min(high * 0.46f, plot.w * 0.17f), y = plot.y + high * 0.47f;
        const float left = plot.x + plot.w * 0.24f, right = plot.right() - plot.w * 0.24f, below = y + r + 3.0f, mid = plot.cx();
        const float worn = static_cast<float>(age_.shown() / 100.0);
        const Color tape = ink().mix(t.warn, 0.35f * worn);
        // The tape runs from one reel past the head to the other.
        c.line(left - r * 0.75f, y + r * 0.62f, mid - 13.0f, below, tape.withAlpha(0.8f), 1.4f);
        c.line(mid + 13.0f, below, right + r * 0.75f, y + r * 0.62f, tape.withAlpha(0.8f), 1.4f);
        c.box({mid - 13.0f, below - 5.0f, 26.0f, 9.0f}, t.raised, 2.5f);
        c.box({mid - 3.0f, below - 3.0f, 6.0f, 5.0f}, link_.isActive() ? t.warn : t.textFaint, 1.0f);
        reel(c, left, y, r, 0.78f, tape);
        reel(c, right, y, r, 0.56f, tape);
        // How it wavers.
        const float base = plot.bottom() - strip * 0.5f;
        c.rect({plot.x, base, plot.w, c.hairline()}, t.gridBeat);
        line_.resize(wobble_.size());
        for (std::size_t i = 0; i < wobble_.size(); ++i) line_[i] = {plot.x + plot.w * static_cast<float>(i) / static_cast<float>(wobble_.size() - 1), base - std::clamp(wobble_[i] / 1.6f, -1.0f, 1.0f) * strip * 0.48f};
        c.polyline(line_, tape, 1.5f);
        // Hiss and dust.
        const float hiss = static_cast<float>(noise_.shown() / 100.0);
        for (int i = 0; i < static_cast<int>(hiss * 46.0f); ++i) {
            const auto seed = static_cast<std::uint64_t>(i) + (link_.isActive() ? static_cast<std::uint64_t>(c.time * 14.0) * 97u : 0u);
            c.rect({plot.x + plot.w * hashUnit(seed, 3), plot.y + plot.h * hashUnit(seed, 4), 1.0f, 1.0f}, t.text.withAlpha(0.30f));
        }
        for (const auto& s : specks_)
            if (s.light > 0.01f) c.rect({plot.x + plot.w * s.x, plot.y + plot.h * s.y, 2.5f, 2.5f}, t.text.withAlpha(s.light));
    }

private:
    void reel(Canvas& c, float x, float y, float r, float full, Color tape) const {
        const Theme& t = theme();
        c.circle(x, y, r, t.lcd.mix(t.raised, 0.25f), t.textFaint.withAlpha(0.6f), 1.2f);
        c.circle(x, y, r * full, tape.mix(t.lcd, 0.62f), tape.withAlpha(0.7f), 1.0f);
        c.circle(x, y, r * 0.30f, t.raised, t.lcd, 1.0f);
        for (int i = 0; i < 3; ++i) {
            const float a = static_cast<float>(turn_ + i * 120.0) * std::numbers::pi_v<float> / 180.0f;
            c.line(x + std::sin(a) * r * 0.10f, y - std::cos(a) * r * 0.10f, x + std::sin(a) * r * 0.27f, y - std::cos(a) * r * 0.27f, t.lcd, 2.6f);
            c.circle(x + std::sin(a + 1.05f) * r * 0.90f, y - std::cos(a + 1.05f) * r * 0.90f, std::max(1.0f, r * 0.045f), t.textFaint.withAlpha(0.7f));
        }
    }
    struct Speck { float x = 0.0f, y = 0.0f, light = 0.0f; };
    const Param age_, noise_, crackle_;
    Spring speed_{0.0f, 0.4f};
    double turn_ = 20.0, waited_ = 0.0;
    History wobble_{160};
    std::array<Speck, 24> specks_;
    int next_ = 0;
    Line line_;
};

}  // namespace

// ------------------------------------------------------------------------------------------- bodies
Body filter(DeviceLink& link) {
    DeviceLink* l = &link;
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"Filter", "滤波"}, 14);
    s.titleView(std::make_unique<ParamSegments>(link, link.param("mode"), std::vector<Caption>{{"LP", "低通"}, {"HP", "高通"}, {"BP", "带通"}, {"Notch", "陷波"}}, Caption(), false), 168);
    s.picture(std::make_unique<FilterPicture>(link), {96.0f, 190.0f, 300.0f});
    for (const char* p : {"cutoff", "resonance"}) s.knob(p);
    s.add<ParamSegments>(4, link, link.param("slope"), std::vector<Caption>{{"12"}, {"24"}}, Caption{"dB / octave", "dB / 八度"});
    for (const char* p : {"drive", "mix", "output"}) s.knob(p);

    auto& lfo = body->section({"LFO"}, 7);
    const auto moves = [p = link.param("lfo_depth")] { return p.live() != 0.0; };
    lfo.titleView(std::make_unique<ParamTitleChoice>(link, link.param("shape")), 92);
    lfo.picture(std::make_unique<LfoWavePicture>(link, link.param("shape"), link.param("phase"), link.param("lfo_depth"), [l] { return l->visual(2); }), {30.0f, 48.0f, 120.0f});
    lfo.knob("lfo_depth");
    addRate(link, lfo, "sync", "rate");
    lfo.usedWhile(moves);

    auto& envelope = body->section({"Envelope and stereo", "包络与立体声"}, 8);
    const auto follows = [p = link.param("envelope")] { return p.live() != 0.0; };
    envelope.knob("envelope");
    envelope.knob("attack");
    envelope.usedWhile(follows);
    envelope.knob("release");
    envelope.usedWhile(follows);
    envelope.knob("phase");
    envelope.usedWhile(moves);
    return body;
}

Body saturator(DeviceLink& link) {
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"Drive", "驱动"}, 12);
    s.titleView(std::make_unique<ParamSegments>(link, link.param("type"), std::vector<Caption>{}, Caption(), false), 236);
    auto shaper = std::make_unique<ShaperPicture>(link);
    auto wave = std::make_unique<WavePicture>(link, [p = shaper.get()](double phase) { return std::clamp(p->shape(0.8f * static_cast<float>(std::sin(2.0 * std::numbers::pi * phase))), -1.0f, 1.0f); }, 2.0);
    wave->setTip({"A plain tone behind the curve", "一个纯音经过曲线之后"});
    s.picture(std::make_unique<PicturePair>(link.ui, std::move(shaper), std::move(wave)), {96.0f, 180.0f, 290.0f});
    for (const char* p : {"drive", "tone", "keep_lows", "mix", "output"}) s.knob(p);
    return body;
}

Body crusher(DeviceLink& link) {
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"Converter", "转换器"}, 13);
    s.titleView(std::make_unique<ParamSegments>(link, link.param("converter"), std::vector<Caption>{}, Caption(), false), 232);
    s.picture(std::make_unique<CrusherPicture>(link), {96.0f, 150.0f, 290.0f});
    const auto hasBits = [p = link.param("converter")] { return p.choice() != 3; };
    s.knob("bits");
    s.usedWhile(hasBits);
    for (const char* p : {"rate", "jitter"}) s.knob(p);
    s.add<ParamSegments>(6, link, link.param("playback"));
    for (const char* p : {"drive", "tone", "mix", "output"}) s.knob(p);
    return body;
}

Body lofi(DeviceLink& link) {
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"Tape and dust", "磁带与灰尘"}, 10);
    s.picture(std::make_unique<TapePicture>(link), {96.0f, 150.0f, 250.0f});
    for (const char* p : {"age", "wow", "flutter", "drive", "noise", "crackle", "low_cut", "high_cut", "mix", "output"}) s.knob(p);
    return body;
}

}  // namespace bitlody::ui::bodies
