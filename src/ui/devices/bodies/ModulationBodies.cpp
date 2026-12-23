// Chorus, flanger, phaser, tremolo, stutter and the stereo tool.
#include "core/Model.h"
#include "devices/effects/EffectCurves.h"
#include "devices/effects/Sync.h"
#include "engine/Engine.h"
#include "ui/controls/Displays.h"
#include "ui/devices/bodies/Bodies.h"
#include "ui/devices/bodies/Common.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <numbers>
#include <utility>
#include <vector>

namespace bitlody::ui::bodies {

namespace {

namespace fonts = gfx::fonts;

float decibels(double gain) noexcept { return static_cast<float>(20.0 * std::log10(std::max(1.0e-4, gain))); }

// ------------------------------------------------------------------------------------------ chorus
// The copies of the sound as ribbons: how late each one is, up and down, while time runs to the left.
class ChorusPicture final : public Picture {
public:
    explicit ChorusPicture(DeviceLink& link) : Picture(link), rate_(link.param("rate")), depth_(link.param("depth")), delay_(link.param("delay")), voices_(link.param("voices")), spread_(link.param("spread")) {
        setTip({"The voices\nEach line is a copy of the sound that wavers in time", "声部\n每条线是一份在时间上摇摆的拷贝"});
    }
    void tick(double dt) override {
        Picture::tick(dt);
        run_.set(link_.isActive() ? 1.0f : 0.0f);
        animate(run_, dt);
        cycles_ += dt * std::min(4.0, rate_.live()) * static_cast<double>(run_.value());
        for (std::size_t i = 0; i < there_.size(); ++i) {
            there_[i].set(static_cast<int>(i) < voices_.choice() ? 1.0f : 0.0f);
            animate(there_[i], dt);
        }
    }

protected:
    void drawPicture(Canvas& c, RectF plot) override {
        const Theme& t = theme();
        drawGrid(c, plot, 4, 4);
        const float middle = 0.80f - 0.46f * delay_.place(), swing = 0.02f + 0.17f * static_cast<float>(depth_.shown() / 100.0);
        c.rect({plot.x, plot.bottom() - 2.0f, plot.w, c.hairline()}, t.textFaint.withAlpha(0.8f));
        note(c, plot.inset(0.0f, 5.0f), ui.tr("Original", "原声"), Align::left, true);
        for (std::size_t i = there_.size(); i-- > 0;) {
            const float there = there_[i];
            if (there < 0.01f) continue;
            static constexpr std::array<double, 6> kSpeeds = {1.0, 0.87, 1.13, 0.94, 1.21, 0.79};         // as in the effect
            const auto at = [&](double x) { return middle + swing * static_cast<float>(std::sin(2.0 * std::numbers::pi * ((cycles_ - (1.0 - x) * 1.6) * kSpeeds[i] + static_cast<double>(i) / 6.0))); };
            sample(line_, plot, [&](float x) { return 1.0f - at(x) + 0.12f; }, 3.0f);
            const Color color = ink().mix(t.text, 0.10f * static_cast<float>(i)).withAlpha((0.95f - 0.11f * static_cast<float>(i)) * there);
            stroke(c, line_, color, 1.8f);
            if (run_ > 0.02f) drawDot(c, line_.back().x - 1.0f, line_.back().y, color.fade(run_), 2.6f);
        }
    }

private:
    const Param rate_, depth_, delay_, voices_, spread_;
    Spring run_{0.0f, 0.2f};
    std::array<Spring, 6> there_{Spring(0, 0.14f), Spring(0, 0.14f), Spring(0, 0.14f), Spring(0, 0.14f), Spring(0, 0.14f), Spring(0, 0.14f)};
    double cycles_ = 0.35;
    Line line_;
};

// -------------------------------------------------------------------------------- flanger, phaser
// The response with its notches, for the left (filled) and the right side, as they move.
class NotchPicture final : public Picture {
public:
    using Response = std::function<float(double hz, float now)>;          // dB; now: what the visuals say about a side
    NotchPicture(DeviceLink& link, Response response, std::function<float()> centre) : Picture(link), response_(std::move(response)), centre_(std::move(centre)) {
        setTip({"The notches\nFrequencies that vanish, left filled and right as a line", "陷波\n被抵消的频率，填充是左声道，线是右声道"});
    }

protected:
    void drawPicture(Canvas& c, RectF plot) override {
        drawHzGrid(c, theme(), plot, true);
        c.rect({plot.x, plot.bottom() - plot.h * place(0.0f), plot.w, c.hairline()}, theme().gridBeat.fade(0.8f));
        const bool live = link_.isActive() && link_.visual(0) > 0.0f;
        const float left = live ? link_.visual(0) : centre_(), right = live ? link_.visual(1) : left;
        if (isStale() || left != left_ || right != right_) {
            left_ = left;
            right_ = right;
            sample(lineL_, plot, [&](float x) { return place(response_(SpectrumDisplay::hzAt(x), left)); }, 1.5f);
            sample(lineR_, plot, [&](float x) { return place(response_(SpectrumDisplay::hzAt(x), right)); }, 1.5f);
        }
        if (right != left) stroke(c, lineR_, ink().withAlpha(0.5f), 1.3f);
        drawCurve(c, plot, lineL_, ink(), 0.0f, 0.26f, 1.7f);
    }
    RectF plotArea() const override { return area().inset(1.0f, 3.0f); }

private:
    static float place(float db) noexcept { return std::clamp((db + 40.0f) / 58.0f, 0.0f, 1.05f); }
    const Response response_;
    const std::function<float()> centre_;
    float left_ = -1.0f, right_ = -1.0f;
    Line lineL_, lineR_;
};

float combDb(double hz, double milliseconds, double feedback, double mix) noexcept {
    const std::complex<double> late = std::polar(1.0, -2.0 * std::numbers::pi * hz * milliseconds * 0.001);
    const double gain = std::abs(1.0 - mix + mix * late / (1.0 - feedback * late));
    // Where the teeth stand closer than the picture can show, only their mean is drawn.
    const double teeth = 1000.0 / milliseconds / hz * 40.0, seen = std::clamp(teeth / 3.0 - 0.7, 0.0, 1.0);
    const double mean = std::sqrt((1.0 - mix) * (1.0 - mix) + mix * mix / (1.0 - feedback * feedback));
    return decibels(gain) * static_cast<float>(seen) + decibels(mean) * static_cast<float>(1.0 - seen);
}

float phaserDb(double hz, double centre, int stages, double feedback, double mix) noexcept {
    const std::complex<double> s(0.0, hz / centre), one = (1.0 - s) / (1.0 + s);
    std::complex<double> all = 1.0;
    for (int i = 0; i < stages; ++i) all *= one;
    return decibels(std::abs(1.0 - mix + mix * all / (1.0 - feedback * all)));
}

// ------------------------------------------------------------------------------------------ tremolo
class TremoloPicture final : public Picture {
public:
    explicit TremoloPicture(DeviceLink& link) : Picture(link), depth_(link.param("depth")), shape_(link.param("shape")), width_(link.param("width")), phase_(link.param("phase")) {
        setTip({"Volume over two cycles\nFilled left, line right", "两个周期内的音量\n填充是左声道，线是右声道"});
    }

protected:
    void drawPicture(Canvas& c, RectF plot) override {
        const Theme& t = theme();
        if (isStale()) {
            const auto gain = [this](double cycles) {
                const double whole = std::floor(cycles);
                return 1.0f - static_cast<float>(depth_.shown() / 100.0) * (1.0f - tremoloGain(static_cast<LfoShape>(shape_.choice()), width_.shown() / 100.0, cycles - whole, static_cast<std::int64_t>(whole) + 5));
            };
            sample(left_, plot, [&](float x) { return gain(static_cast<double>(x) * 1.9999); }, 1.0f);
            sample(right_, plot, [&](float x) { return gain(static_cast<double>(x) * 1.9999 + phase_.shown() / 360.0); }, 1.0f);
        }
        drawGrid(c, plot, 4, 2);
        if (phase_.shown() > 0.5) stroke(c, right_, ink().withAlpha(0.55f), 1.4f);
        drawCurve(c, plot, left_, ink(), 0.0f, 0.28f, 2.0f);
        if (!link_.isActive()) return;
        const float x = plot.x + plot.w * 0.5f * link_.visual(2);
        c.rect({x, plot.y, c.hairline(), plot.h}, t.text.withAlpha(0.22f));
        drawDot(c, x, plot.bottom() - plot.h * std::clamp(link_.visual(1), 0.0f, 1.0f), ink().withAlpha(0.6f), 2.6f);
        drawDot(c, x, plot.bottom() - plot.h * std::clamp(link_.visual(0), 0.0f, 1.0f), ink(), 3.4f);
    }

private:
    const Param depth_, shape_, width_, phase_;
    Line left_, right_;
};

// ----------------------------------------------------------------------------------------- stutter
// One interval of the song: where a slice is caught, and how it comes back again and again.
class StutterPicture final : public Picture {
public:
    explicit StutterPicture(DeviceLink& link)
        : Picture(link), interval_(link.param("interval")), offset_(link.param("offset")), length_(link.param("length")), grid_(link.param("grid")), gate_(link.param("gate")), decay_(link.param("decay")), drop_(link.param("drop")), hold_(link.param("hold")) {
        setTip({"One interval\nThe coloured part is the slice that is repeated", "一个间隔\n彩色部分是被重复的切片"});
    }

protected:
    void drawPicture(Canvas& c, RectF plot) override {
        const Theme& t = theme();
        const double interval = std::max(0.0625, fx::kLengthChoice.beats(interval_.choice())), length = std::min(interval, fx::kLengthChoice.beats(length_.choice())), grid = std::max(1.0 / 64.0, fx::kLengthChoice.beats(grid_.choice()));
        const double start = std::fmod(0.25 * offset_.shown(), interval);
        const float perBeat = plot.w / static_cast<float>(interval), middle = plot.cy();
        const int lines = static_cast<int>(interval * 4.0 + 0.01);
        for (int i = 0; i <= lines && lines <= 64; ++i) c.rect({plot.x + perBeat * 0.25f * static_cast<float>(i), plot.y, c.hairline(), plot.h}, t.gridBeat.fade(i % 4 == 0 ? 0.9f : 0.35f));
        const bool all = hold_.on(), active = link_.isActive() && link_.visual(0) > 0.5f;
        const int now = active ? static_cast<int>(link_.visual(1)) : -1;
        // Bars of a made-up sound. In the stutter they are taken from its first slice.
        constexpr float kPitch = 3.0f;
        const int bars = static_cast<int>(plot.w / kPitch);
        for (int i = 0; i < bars; ++i) {
            const double beat = (static_cast<double>(i) + 0.5) * static_cast<double>(kPitch / perBeat);
            double since = beat - start;
            if (since < 0.0) since += interval;                     // it can reach across the end
            const bool inside = all || since < length;
            float high = 0.0f, glow = 0.0f;
            Color color = t.textFaint.withAlpha(0.65f);
            if (inside) {
                const double slice = std::floor(since / grid + 1.0e-6), into = since / grid - slice;
                const float n = static_cast<float>(slice);
                const double speed = std::exp2(-std::min(36.0, drop_.shown() * slice) / 12.0);
                if (slice < 0.5 || into < gate_.shown() / 100.0) high = sound(start + into * grid * speed) * std::pow(1.0f - static_cast<float>(decay_.shown() / 100.0), n);
                color = slice < 0.5 ? ink() : ink().mix(t.text, 0.18f).withAlpha(0.85f);
                if (now >= 0 && static_cast<int>(slice) == now) glow = 1.0f;
            } else {
                high = sound(beat);
            }
            high = std::max(1.0f, high * plot.h * 0.42f);
            c.box({plot.x + static_cast<float>(i) * kPitch, middle - high, kPitch - 1.0f, 2.0f * high}, color.mix(t.text, 0.45f * glow), 1.0f);
        }
        if (!all) {
            for (double at = 0.0; at < length - 1.0e-6 && length / grid < 80.0; at += grid) {
                const auto x = static_cast<float>(std::fmod(start + at, interval)) * perBeat;
                c.rect({plot.x + x, plot.y, c.hairline(), plot.h}, ink().withAlpha(0.55f));
            }
        }
        if (const auto song = ui.engine().transport(); song.playing) {
            const double beat = std::fmod(song.tick / static_cast<double>(kTicksPerBeat), interval);
            c.rect({plot.x + static_cast<float>(beat) * perBeat - 0.5f, plot.y, 1.5f, plot.h}, t.play.withAlpha(0.9f));
        }
    }

private:
    // Two hits and something in between, the same every time.
    static float sound(double beat) noexcept {
        const auto step = static_cast<std::uint64_t>(std::max(0.0, beat * 4.0));
        const double into = beat * 4.0 - std::floor(beat * 4.0);
        const float hit = step % 4 == 0 ? 1.0f : 0.35f + 0.5f * hashUnit(step, 17);
        return hit * static_cast<float>(std::exp(-into * 2.4)) * (0.72f + 0.28f * hashUnit(static_cast<std::uint64_t>(beat * 64.0), 5));
    }
    const Param interval_, offset_, length_, grid_, gate_, decay_, drop_, hold_;
};

// ------------------------------------------------------------------------------------------ stereo
// The room in front of the listener. The fan is what pan and width make of it, the cloud is the sound now:
// upright for mono, wide for stereo, lying flat when the sides cancel each other.
class StereoPicture final : public HandlePicture {
public:
    explicit StereoPicture(DeviceLink& link) : HandlePicture(link), pan_(link.param("pan")), width_(link.param("width")) {
        setTip({"Stereo field\nDrag the tip of the fan to pan and its edge for the width", "声场\n拖动扇形顶端改变声像，拖动边缘改变宽度"});
    }

protected:
    void drawPicture(Canvas& c, RectF plot) override {
        const Theme& t = theme();
        const float x = plot.cx(), y = plot.bottom() - 13.0f, r = radius(plot);
        for (const float part : {0.5f, 1.0f}) c.ring(x, y, r * part, c.hairline() * 1.2f, -90.0f, 90.0f, t.gridBeat);
        for (const float a : {-45.0f, 0.0f, 45.0f}) c.line(x, y, x + r * sine(a), y - r * cosine(a), t.gridBeat.fade(0.8f), c.hairline());
        c.line(x - r, y, x + r, y, t.gridBeat, c.hairline());
        c.text(fonts::tiny, x - r * 0.76f, y - r * 0.72f, "L", t.lcdDim.mix(t.textDim, 0.5f), Align::center);
        c.text(fonts::tiny, x + r * 0.76f, y - r * 0.72f, "R", t.lcdDim.mix(t.textDim, 0.5f), Align::center);
        const float from = std::max(-90.0f, panAngle() - fan()), to = std::min(90.0f, panAngle() + fan());
        sector(c, x, y, r * 0.94f, from, to, ink().withAlpha(0.17f));
        c.ring(x, y, r * 0.94f, 1.8f, from, std::max(to, from + 1.0f), ink().withAlpha(0.9f));

        // The cloud: middle and side with the ratio that belongs to the correlation.
        const auto* v = link_.visuals();
        const float loud = level();
        if (v != nullptr && link_.isActive() && loud > 0.0f) {
            v->output.read(samples_.data(), static_cast<int>(samples_.size()));
            float peak = 0.02f;
            for (const float s : samples_) peak = std::max(peak, std::abs(s));
            correlation_ += (link_.visual(0) - correlation_) * 0.2f;
            balance_ += (link_.visual(1) - balance_) * 0.2f;
            const float side = std::sqrt(std::clamp((1.0f - correlation_) / std::max(0.02f, 1.0f + correlation_), 0.0f, 9.0f)), scale = r * (0.35f + 0.6f * loud) / peak / std::max(1.0f, side * 0.8f);
            for (std::size_t i = 0; i < 160; ++i) {
                const float mid = std::abs(samples_[i * 3]), apart = samples_[i * 3 + 251] * side + balance_ * mid;
                const float px = apart * scale, py = mid * scale, reach = std::hypot(px, py);
                if (reach > r * 0.97f || reach < 1.0f) continue;
                c.rect({x + px - 0.75f, y - py - 0.75f, 1.6f, 1.6f}, ink().lighter(t.dark ? 0.35f : 0.0f).withAlpha(0.35f + 0.5f * reach / r));
            }
        }
        // Correlation: from out of phase to mono.
        const float left = plot.x + 14.0f, room = plot.w - 28.0f, line = plot.bottom() - 4.0f;
        c.box({left, line - 1.5f, room, 3.0f}, t.meterOff, 1.5f);
        c.text(fonts::tiny, plot.x + 2.0f, line + 3.0f, "-1", t.textFaint);
        c.text(fonts::tiny, plot.right(), line + 3.0f, "+1", t.textFaint, Align::right);
        if (link_.isActive()) {
            const float at = left + room * (0.5f + 0.5f * std::clamp(correlation_, -1.0f, 1.0f));
            c.box({std::min(at, left + room * 0.5f), line - 1.5f, std::abs(at - left - room * 0.5f), 3.0f}, correlation_ < -0.1f ? t.danger : ink(), 1.5f);
            c.circle(at, line, 3.0f, correlation_ < -0.1f ? t.danger : ink().lighter(0.3f));
        }
        drawHandles(c, plot);
    }
    void layHandles(std::vector<Handle>& all) override {
        const RectF plot = plotArea();
        const float r = radius(plot) * 0.94f, y = plot.bottom() - 13.0f, edge = std::min(90.0f, panAngle() + fan());
        const auto at = [&](float angle) { return gfx::Point{(plot.cx() + r * sine(angle) - plot.x) / plot.w, (plot.bottom() - y + r * cosine(angle)) / plot.h}; };
        const auto tip = at(panAngle()), side = at(edge);
        all.push_back({tip.x, tip.y, {pan_}});
        all.push_back({side.x, side.y, {width_}});
    }
    void moveHandle(int handle, float x, float y) override {
        const RectF plot = plotArea();
        const float dx = plot.x + plot.w * x - plot.cx(), dy = plot.h * y - 13.0f, angle = std::atan2(dx, std::max(0.0f, dy)) * 180.0f / std::numbers::pi_v<float>;
        if (handle == 0) link_.change({{pan_, std::abs(angle) < 2.0f ? 0.0 : static_cast<double>(angle) / 45.0 * 100.0}});
        else link_.change({{width_, static_cast<double>(std::clamp((angle - panAngle() - 2.0f) / 80.0f, 0.0f, 1.0f)) * 200.0}});
    }

private:
    // A slice of a disc that opens upwards, put together from upright strips. Degrees: -90..90, 0 is up.
    static void sector(Canvas& c, float x, float y, float r, float from, float to, Color color) {
        // Where a ray at this angle is above a place beside the middle; the flat ones are the floor.
        const auto ray = [](float degrees, float dx) { return std::abs(degrees) > 89.5f ? 0.0f : dx / std::tan(degrees * std::numbers::pi_v<float> / 180.0f); };
        const float left = from >= 0.0f ? 0.0f : r * sine(std::max(from, -90.0f)), right = to <= 0.0f ? 0.0f : r * sine(std::min(to, 90.0f)), step = 1.0f;
        const auto upper = [&](float dx) {
            const float arc = std::sqrt(std::max(0.0f, r * r - dx * dx));
            if (dx > 0.0f && from > 0.0f) return std::min(arc, ray(from, dx));
            if (dx < 0.0f && to < 0.0f) return std::min(arc, ray(to, dx));
            return arc;
        };
        const auto lower = [&](float dx) { return dx > 0.0f ? ray(to, dx) : dx < 0.0f ? ray(from, dx) : 0.0f; };
        // Leaning to one side, the slice begins at the middle of the disc.
        const float first = std::min(left, 0.0f), last = std::max(right, 0.0f);
        for (float at = first; at < last; at += step) {
            const float next = std::min(at + step, last), a = at + 0.001f, b = next - 0.001f;
            const float topA = upper(a), topB = upper(b), lowA = std::min(lower(a), topA), lowB = std::min(lower(b), topB);
            c.trapezoid(x + at, next - at, y - topA, y - topB, y - lowA, y - lowB, color);
        }
    }
    static float sine(float degrees) noexcept { return std::sin(degrees * std::numbers::pi_v<float> / 180.0f); }
    static float cosine(float degrees) noexcept { return std::cos(degrees * std::numbers::pi_v<float> / 180.0f); }
    static float radius(RectF plot) noexcept { return std::min(plot.w * 0.5f - 6.0f, plot.h - 19.0f); }
    float panAngle() const noexcept { return static_cast<float>(pan_.shown() / 100.0) * 45.0f; }
    float fan() const noexcept { return 2.0f + 80.0f * static_cast<float>(width_.shown() / 200.0); }
    const Param pan_, width_;
    std::array<float, 768> samples_{};
    float correlation_ = 1.0f, balance_ = 0.0f;
};

}  // namespace

// ------------------------------------------------------------------------------------------- bodies
Body chorus(DeviceLink& link) {
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"Voices", "声部"}, 10);
    s.picture(std::make_unique<ChorusPicture>(link), {84.0f, 150.0f, 250.0f});
    for (const char* p : {"rate", "depth", "delay", "voices", "spread", "feedback", "low_cut", "high_cut", "mix"}) s.knob(p);
    return body;
}

Body flanger(DeviceLink& link) {
    DeviceLink* l = &link;
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"Comb", "梳状滤波"}, 11);
    const Param delay = link.param("delay"), feedback = link.param("feedback"), mix = link.param("mix");
    s.picture(std::make_unique<NotchPicture>(link, [=](double hz, float ms) { return combDb(hz, std::max(0.02, static_cast<double>(ms)), std::clamp(feedback.shown() / 100.0, -0.95, 0.95), mix.shown() / 100.0); },
                                             [=] { return static_cast<float>(delay.shown()); }), {84.0f, 170.0f, 260.0f});
    for (const char* p : {"delay", "feedback", "mix"}) s.knob(p);
    auto& motion = body->section({"Motion", "运动"}, 7);
    motion.titleView(std::make_unique<ParamTitleChoice>(link, link.param("shape")), 92);
    motion.picture(std::make_unique<LfoWavePicture>(link, link.param("shape"), link.param("phase"), link.param("depth"), [l, delay, depth = link.param("depth")] {
        const double octaves = 2.0 * depth.live() / 100.0;                  // from the sweep back to the LFO
        return octaves > 0.01 && l->visual(0) > 0.0f ? static_cast<float>(std::log2(static_cast<double>(l->visual(0)) / delay.live()) / octaves) : 0.0f;
    }), {40.0f, 70.0f, 130.0f});
    addRate(link, motion, "sync", "rate");
    motion.knob("depth");
    motion.knob("phase");
    return body;
}

Body phaser(DeviceLink& link) {
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"Notches", "陷波"}, 11);
    const Param centre = link.param("centre"), feedback = link.param("feedback"), mix = link.param("mix"), stages = link.param("stages");
    s.picture(std::make_unique<NotchPicture>(link, [=](double hz, float now) { return phaserDb(hz, std::max(20.0, static_cast<double>(now)), 2 * (stages.choice() + 1), std::clamp(feedback.shown() / 100.0, -0.95, 0.95), mix.shown() / 100.0); },
                                             [=] { return static_cast<float>(centre.shown()); }), {84.0f, 170.0f, 260.0f});
    s.knob("centre");
    s.add<ParamSegments>(7, link, stages);
    s.knob("feedback");
    s.knob("mix");
    auto& motion = body->section({"Motion", "运动"}, 7);
    motion.titleView(std::make_unique<ParamTitleChoice>(link, link.param("shape")), 92);
    DeviceLink* l = &link;
    motion.picture(std::make_unique<LfoWavePicture>(link, link.param("shape"), link.param("phase"), link.param("depth"), [l, centre, depth = link.param("depth")] {
        const double octaves = 2.5 * depth.live() / 100.0;                  // from the sweep back to the LFO
        return octaves > 0.01 && l->visual(0) > 0.0f ? static_cast<float>(std::log2(static_cast<double>(l->visual(0)) / centre.live()) / octaves) : 0.0f;
    }), {40.0f, 70.0f, 130.0f});
    addRate(link, motion, "sync", "rate");
    motion.knob("depth");
    motion.knob("phase");
    return body;
}

Body tremolo(DeviceLink& link) {
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"Volume", "音量"}, 11);
    s.titleView(std::make_unique<ParamTitleChoice>(link, link.param("shape")), 92);
    s.picture(std::make_unique<TremoloPicture>(link), {84.0f, 170.0f, 260.0f});
    addRate(link, s, "sync", "rate");
    for (const char* p : {"depth", "width", "phase", "smooth"}) s.knob(p);
    return body;
}

Body stutter(DeviceLink& link) {
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"One interval", "一个间隔"}, 14);
    const Param hold = link.param("hold");
    const auto timed = [hold] { return !hold.on(); };
    s.picture(std::make_unique<StutterPicture>(link), {84.0f, 150.0f, 320.0f});
    s.choice("interval", 3);
    s.usedWhile(timed);
    s.knob("offset");
    s.usedWhile(timed);
    s.choice("length", 3);
    s.usedWhile(timed);
    s.choice("grid", 3);
    s.toggle("hold");
    for (const char* p : {"chance", "variation", "gate", "decay", "drop", "mix"}) s.knob(p);
    return body;
}

Body stereo(DeviceLink& link) {
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"Stereo field", "声场"}, 10);
    s.picture(std::make_unique<StereoPicture>(link), {96.0f, 168.0f, 250.0f});
    for (const char* p : {"gain", "pan", "width"}) s.knob(p);
    s.knob("mono_below", {"Mono below", "低频单声道"});
    s.toggle("swap");
    s.choice("pan_law", 4);
    s.toggle("flip_left");
    s.toggle("flip_right");
    s.toggle("dc_filter");
    return body;
}

}  // namespace bitlody::ui::bodies
