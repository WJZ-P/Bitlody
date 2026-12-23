// Delay and reverb.
#include "devices/effects/EffectCurves.h"
#include "devices/effects/Sync.h"
#include "engine/Engine.h"
#include "ui/devices/bodies/Bodies.h"
#include "ui/devices/bodies/Common.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui::bodies {

namespace {

namespace fonts = gfx::fonts;

// ------------------------------------------------------------------------------------------- delay
// Every echo as a column: the left side upwards, the right side downwards. The first ones can be dragged.
class DelayPicture final : public HandlePicture {
public:
    explicit DelayPicture(DeviceLink& link)
        : HandlePicture(link), mode_(link.param("mode")), link2_(link.param("link")), feedback_(link.param("feedback")), freeze_(link.param("freeze")), highCut_(link.param("high_cut")), width_(link.param("width")) {
        for (int c = 0; c < 2; ++c) {
            sync_[c] = link.param(c == 0 ? "sync_left" : "sync_right");
            free_[c] = link.param(c == 0 ? "left" : "right");
        }
        setTip({"Echoes\nLeft up, right down. Drag the first echoes sideways, the second one up and down for the feedback", "回声\n上方左声道，下方右声道。左右拖第一个回声改时间，上下拖第二个改反馈"});
    }
    void tick(double dt) override {
        HandlePicture::tick(dt);
        // Not while something is held, or the picture would run away under the hand.
        if (held() < 0) span_.set(static_cast<float>(std::max(seconds(0), seconds(1)) * 4.6));
        if (!placed_) span_.snap(span_.target());
        placed_ = true;
        animate(span_, dt);
        for (int c = 0; c < 2; ++c) {
            time_[c].set(static_cast<float>(seconds(c)));
            if (held() >= 0) time_[c].snap(time_[c].target());
            animate(time_[c], dt);
        }
        const float now = link_.isActive() ? std::clamp(1.0f + gainToDb(link_.visual(3)) / 48.0f, 0.0f, 1.0f) : 0.0f;
        glow_ = std::max(now, glow_ - static_cast<float>(dt) * 2.0f);
    }

protected:
    void drawPicture(Canvas& c, RectF plot) override {
        const Theme& t = theme();
        const double beat = 60.0 / std::max(20.0, ui.engine().transport().bpm);
        for (int i = 1; i * beat < static_cast<double>(span_.value()) && i < 65; ++i) c.rect({xOf(static_cast<float>(i * beat), plot), plot.y, c.hairline(), plot.h}, t.gridBeat.fade(i % 4 == 0 ? 0.9f : 0.45f));
        c.rect({plot.x, plot.cy(), plot.w, c.hairline()}, t.gridBeat);
        c.box({plot.x + 1.0f, plot.y + plot.h * 0.06f, 3.0f, plot.h * 0.88f}, t.text.withAlpha(0.55f), 1.5f);          // the sound itself
        const float fade = freeze_.on() ? 1.0f : static_cast<float>(feedback_.shown() / 100.0);
        const bool bounces = mode_.choice() == 1;
        // Each round loses brightness as well.
        const float dull = freeze_.on() ? 0.0f : 0.10f * (1.0f - highCut_.place());
        for (int side = 0; side < 2; ++side) {
            const float first = time_[side], other = time_[1 - side];
            float at = bounces && side == 1 ? other + first : first, high = bounces && side == 1 ? std::min(1.0f, fade) : 1.0f;
            const float step = bounces ? first + other : first, factor = bounces ? fade * fade : fade;
            for (int n = 0; n < 60 && at < span_.value() && high > 0.012f; ++n, at += step, high = std::min(1.05f, high * factor)) {
                const float x = xOf(at, plot), h = std::max(1.5f, plot.h * 0.44f * std::min(1.0f, high));
                const Color color = ink().mix(t.lcd, std::min(0.6f, dull * static_cast<float>(n))).withAlpha(0.45f + 0.55f * std::min(1.0f, high));
                const RectF bar{x - 2.0f, side == 0 ? plot.cy() - h : plot.cy() + 1.0f, 4.0f, h};
                if (glow_ > 0.02f) c.glow(bar, 2.0f, 6.0f, ink().withAlpha(0.45f * glow_ * std::min(1.0f, high) * t.glow));
                c.box(bar, color, 2.0f);
            }
        }
        note(c, plot, "L  " + timeText(0), Align::right);
        note(c, plot, "R  " + timeText(1), Align::right, true);
        drawHandles(c, plot);
    }
    void layHandles(std::vector<Handle>& all) override {
        const RectF plot = plotArea();
        const auto x = [&](float seconds) { return (xOf(seconds, plot) - plot.x) / plot.w; };
        const bool bounces = mode_.choice() == 1;
        const float fade = std::clamp(static_cast<float>(feedback_.shown() / 100.0), 0.0f, 1.0f);
        all.push_back({x(time_[0]), 0.94f, {sync_[0].choice() > 0 ? sync_[0] : free_[0]}});
        if (!link2_.on()) all.push_back({x(bounces ? time_[0].value() + time_[1].value() : time_[1].value()), bounces ? 0.5f - 0.44f * fade : 0.06f, {sync_[1].choice() > 0 ? sync_[1] : free_[1]}});
        else all.push_back({-1.0f, -1.0f, {free_[1]}});                 // keeps the numbers of the others
        const float second = bounces ? 2.0f * time_[0].value() + time_[1].value() : 2.0f * time_[0].value();
        all.push_back({x(second), 0.5f + 0.44f * (bounces ? fade * fade : fade), {feedback_}});
    }
    void moveHandle(int handle, float x, float y) override {
        const RectF plot = plotArea();
        const double seconds = std::max(0.0, static_cast<double>((x * plot.w - kStart) / (plot.w - kStart) * span_.value()));
        const bool bounces = mode_.choice() == 1;
        if (handle == 2) {
            const double high = std::clamp((static_cast<double>(y) - 0.5) / 0.44, 0.0, 1.0);
            link_.change({{feedback_, 100.0 * (bounces ? std::sqrt(high) : high)}});
            return;
        }
        const double wanted = handle == 1 && bounces ? seconds - static_cast<double>(time_[0].value()) : seconds;
        const Param& sync = sync_[handle];
        if (sync.choice() == 0) {
            link_.change({{free_[handle], wanted * 1000.0}});
            return;
        }
        const double beats = wanted * std::max(20.0, ui.engine().transport().bpm) / 60.0;
        int best = 1;
        for (int i = 1; i < static_cast<int>(sync.spec().choices.size()); ++i)
            if (std::abs(fx::kFreeLengthChoice.beats(i) - beats) < std::abs(fx::kFreeLengthChoice.beats(best) - beats)) best = i;
        link_.change({{sync, static_cast<double>(best)}});
    }

private:
    static constexpr float kStart = 6.0f;
    float xOf(float seconds, RectF plot) const noexcept { return plot.x + kStart + (plot.w - kStart) * seconds / std::max(0.01f, span_.value()); }
    double seconds(int side) const noexcept {
        if (link2_.on()) side = 0;
        const double beats = fx::kFreeLengthChoice.beats(sync_[side].choice());
        return std::min(5.0, beats > 0.0 ? beats * 60.0 / std::max(20.0, ui.engine().transport().bpm) : free_[side].live() / 1000.0);
    }
    std::string timeText(int side) const {
        const Param& sync = sync_[link2_.on() ? 0 : side];
        const std::string ms = std::to_string(static_cast<int>(std::lround(seconds(side) * 1000.0))) + " ms";
        return sync.choice() > 0 ? sync.spec().format(sync.choice(), ui.chinese) + "   " + ms : ms;
    }
    const Param mode_, link2_, feedback_, freeze_, highCut_, width_;
    Param sync_[2], free_[2];
    Spring time_[2]{Spring(0.3f, 0.12f), Spring(0.3f, 0.12f)}, span_{2.0f, 0.2f};
    bool placed_ = false;
    float glow_ = 0.0f;
};

// ------------------------------------------------------------------------------------------ reverb
// How a clap would die away: the wait before it, the first reflections, the long tail. The bright part of
// the tail is the treble, which damping takes away first.
class ReverbPicture final : public HandlePicture {
public:
    explicit ReverbPicture(DeviceLink& link)
        : HandlePicture(link), predelay_(link.param("predelay")), size_(link.param("size")), decay_(link.param("decay")), early_(link.param("early")), damping_(link.param("damping")), freeze_(link.param("freeze")) {
        setTip({"A clap in this room\nDrag the dots: when it starts and how strong the first reflections are, the size, and how long it rings", "在这个空间里拍一下手\n拖动圆点调整起点与早期反射、空间大小和余韵长度"});
    }
    void tick(double dt) override {
        HandlePicture::tick(dt);
        const auto take = [&](float& level, int visual) {
            const float now = link_.isActive() ? std::clamp(1.0f + gainToDb(link_.visual(visual)) / 60.0f, 0.0f, 1.0f) : 0.0f;
            level = std::max(now, level - static_cast<float>(dt) * 1.6f);
        };
        take(late_, 0);
        take(first_, 1);
    }

protected:
    void drawPicture(Canvas& c, RectF plot) override {
        const Theme& t = theme();
        drawGrid(c, plot, 4, 2);
        c.box({plot.x + 1.0f, plot.y + plot.h * 0.04f, 3.0f, plot.h * 0.96f}, t.text.withAlpha(0.55f), 1.5f);
        const float start = startX(), cloud = cloudX(), end = endX();
        const Color bright = ink().lighter(t.dark ? 0.25f : 0.0f), body = ink().mix(t.lcd, 0.45f);
        // The tail in thin columns, like an impulse response.
        constexpr float kPitch = 3.0f;
        const float from = plot.x + plot.w * (start + 0.35f * (cloud - start)), to = plot.x + plot.w * (freeze_.on() ? 1.0f : end), treble = 1.0f - 0.82f * static_cast<float>(damping_.shown() / 100.0);
        for (float x = from; x < std::min(to, plot.right()); x += kPitch) {
            const float u = (x - from) / std::max(1.0f, to - from), rise = std::clamp((x - from) / std::max(1.0f, plot.w * (cloud - start) * 0.65f), 0.0f, 1.0f);
            const float noise = 0.62f + 0.38f * hashUnit(static_cast<std::uint64_t>((x - plot.x) / kPitch), 23);
            const float high = freeze_.on() ? 0.55f : 0.78f * std::exp(-3.6f * u) * (1.0f - u * u * u), low = plot.h * high * noise * rise, top = freeze_.on() ? 0.6f * low : low * std::exp(-u * 5.0f * (1.0f - treble)) * (0.35f + 0.65f * treble);
            c.box({x, plot.bottom() - low, kPitch - 1.0f, std::max(1.0f, low)}, body.mix(bright, 0.35f * late_), 1.0f);
            if (top > 1.0f) c.box({x, plot.bottom() - top, kPitch - 1.0f, top}, bright.withAlpha(0.55f + 0.45f * late_), 1.0f);
        }
        // Early reflections, further apart in a large room.
        const float loud = static_cast<float>(early_.shown() / 100.0);
        for (int i = 0; i < 7; ++i) {
            const float part = (static_cast<float>(i) + 0.8f * hashUnit(static_cast<std::uint64_t>(i), 7)) / 7.0f, x = plot.x + plot.w * (start + (cloud - start) * part), high = plot.h * 0.9f * loud * (1.0f - 0.45f * part) * (0.75f + 0.25f * hashUnit(static_cast<std::uint64_t>(i), 9));
            if (high < 1.0f) continue;
            if (first_ > 0.02f) c.glow({x - 1.5f, plot.bottom() - high, 3.0f, high}, 1.5f, 5.0f, bright.withAlpha(0.4f * first_ * t.glow));
            c.box({x - 1.5f, plot.bottom() - high, 3.0f, high}, bright.mix(t.text, 0.25f), 1.5f);
        }
        note(c, plot, freeze_.on() ? ui.tr("Frozen", "已冻结") : decay_.spec().format(decay_.shown(), ui.chinese), Align::right);
        drawHandles(c, plot);
    }
    void layHandles(std::vector<Handle>& all) override {
        all.push_back({startX(), 0.08f + 0.86f * early_.place(), {predelay_, early_}, {"Predelay and early reflections", "预延迟与早期反射"}});
        all.push_back({cloudX(), 0.45f, {size_}});
        all.push_back({endX(), 0.03f, {decay_}});
    }
    void moveHandle(int handle, float x, float y) override {
        const auto place = [](const Param& p, float n) { return p.spec().fromNormal(std::clamp<double>(n, 0.0, 1.0)); };
        if (handle == 0) link_.change({{predelay_, place(predelay_, (x - kFirst) / kPredelay)}, {early_, place(early_, (y - 0.08f) / 0.86f)}}, ui.tr("Predelay and early reflections", "预延迟与早期反射"));
        else if (handle == 1) link_.change({{size_, place(size_, (x - startX() - kLeast) / kSize)}});
        else link_.change({{decay_, place(decay_, (x - cloudX() - kLeast) / (1.0f - cloudX() - kLeast))}});
    }

private:
    static constexpr float kFirst = 0.05f, kPredelay = 0.16f, kLeast = 0.05f, kSize = 0.17f;
    float startX() const noexcept { return kFirst + kPredelay * predelay_.place(); }
    float cloudX() const noexcept { return startX() + kLeast + kSize * size_.place(); }
    float endX() const noexcept { return cloudX() + kLeast + (1.0f - cloudX() - kLeast) * decay_.place(); }
    const Param predelay_, size_, decay_, early_, damping_, freeze_;
    float late_ = 0.0f, first_ = 0.0f;
};

}  // namespace

// ------------------------------------------------------------------------------------------- bodies
Body delay(DeviceLink& link) {
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"Echoes", "回声"}, 15);
    s.titleView(std::make_unique<ParamSegments>(link, link.param("mode"), std::vector<Caption>{}, Caption(), false), 132);
    s.picture(std::make_unique<DelayPicture>(link), {90.0f, 156.0f, 320.0f});
    const Param linked = link.param("link");
    const auto time = [&](const char* sync, const char* free, Caption label) {
        s.choice(sync, 3, label);
        s.knob(free, {"ms", "毫秒"});
        s.usedWhile([p = link.param(sync), linked, right = std::string(sync) == "sync_right"] { return p.choice() == 0 && !(right && linked.on()); });
    };
    time("sync_left", "left", {"Left", "左"});
    time("sync_right", "right", {"Right", "右"});
    s.toggle("link");
    s.knob("feedback");
    s.knob("width");
    s.knob("mix");
    auto& tone = body->section({"In the loop", "回路"}, 6);
    for (const char* p : {"low_cut", "high_cut", "saturation", "mod_rate", "mod_depth"}) tone.knob(p);
    tone.toggle("freeze");
    tone.knob("duck");
    tone.knob("duck_release", {"Release", "闪避释放"});
    tone.usedWhile([p = link.param("duck")] { return p.live() > 0.0; });
    tone.add<ParamSegments>(6, link, link.param("change"));
    return body;
}

Body reverb(DeviceLink& link) {
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"Space", "空间"}, 14);
    s.picture(std::make_unique<ReverbPicture>(link), {90.0f, 160.0f, 300.0f});
    for (const char* p : {"predelay", "size", "decay", "early", "damping", "low_cut", "high_cut", "mod_rate", "mod_depth"}) s.knob(p);
    s.toggle("freeze");
    s.knob("width");
    s.knob("mix");
    return body;
}

}  // namespace bitlody::ui::bodies
