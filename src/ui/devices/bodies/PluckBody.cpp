// The plucked string: where it is plucked and listened to, on a string that swings when it sounds.
#include "ui/devices/bodies/Bodies.h"
#include "ui/devices/bodies/Common.h"
#include "ui/devices/bodies/VoiceSections.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <numbers>
#include <vector>

namespace bitlody::ui::bodies {

namespace {

// The bridge is on the left. The string is drawn in the shape that the pick pulls it into, or swinging.
class StringPicture final : public HandlePicture {
public:
    explicit StringPicture(DeviceLink& link)
        : HandlePicture(link), position_(link.param("position")), pickup_(link.param("pickup")), strings_(link.param("strings")), body_(link.param("body")), amount_(link.param("body_amount")), hardness_(link.param("hardness")), mute_(link.param("mute")) {
        handleReach = 13.0f;
        setTip({"The string\nDrag the pick and the pickup along the string", "琴弦\n沿着琴弦拖动拨片和拾音器"});
    }
    void tick(double dt) override {
        HandlePicture::tick(dt);
        float now = 0.0f;
        if (link_.isActive())
            for (int i = 0; i < 16; ++i) now = std::max(now, link_.visual(i));
        swing_ += (std::clamp(now, 0.0f, 1.0f) - swing_) * std::min(1.0f, static_cast<float>(dt) * (now > swing_ ? 40.0f : 9.0f));
        if (swing_ < 0.002f) swing_ = 0.0f;
        else requestFrame();
        time_ += dt;
    }

protected:
    void drawPicture(Canvas& c, RectF plot) override {
        const Theme& t = theme();
        drawBody(c, plot);
        const float left = plot.x + kEnds, right = plot.right() - kEnds, y = plot.cy(), pick = pickX();
        // Bridge and nut.
        c.box({left - 5.0f, y - 20.0f, 4.0f, 40.0f}, t.raised, 1.5f);
        c.box({right + 1.0f, y - 20.0f, 4.0f, 40.0f}, t.raised, 1.5f);
        const int count = strings_.choice() == 0 ? 1 : 2;
        for (int s = 0; s < count; ++s) {
            const float base = y + (count == 1 ? 0.0f : s == 0 ? -7.0f : 7.0f), high = plot.h * 0.30f / static_cast<float>(count);
            // The first harmonics of a string plucked there, each swinging at its own (much slowed down) speed.
            std::array<float, 8> part;
            for (std::size_t n = 0; n < part.size(); ++n) {
                const float k = static_cast<float>(n + 1);
                part[n] = std::sin(k * std::numbers::pi_v<float> * pick) / (k * k) * 1.6f * (swing_ > 0.0f ? static_cast<float>(std::cos(time_ * 23.0 * static_cast<double>(k) * (s == 1 && strings_.choice() == 2 ? 2.0 : 1.0 + 0.03 * s))) : 1.0f);
            }
            const float amount = swing_ > 0.0f ? swing_ : 0.22f;
            const auto shape = [&](float x) {
                float sum = 0.0f;
                for (std::size_t n = 0; n < part.size(); ++n) sum += part[n] * std::sin(static_cast<float>(n + 1) * std::numbers::pi_v<float> * x);
                return sum;
            };
            line_.clear();
            const int points = std::max(16, static_cast<int>((right - left) / 3.0f));
            for (int i = 0; i <= points; ++i) {
                const float x = static_cast<float>(i) / static_cast<float>(points);
                line_.push_back({left + (right - left) * x, base - high * amount * shape(x)});
            }
            if (swing_ > 0.01f) {
                // The room it swings in.
                for (std::size_t i = 1; i < line_.size(); ++i) {
                    const float a = std::abs(line_[i - 1].y - base) + 1.0f, b = std::abs(line_[i].y - base) + 1.0f;
                    c.trapezoid(line_[i - 1].x, line_[i].x - line_[i - 1].x, base - a, base - b, base + a, base + b, ink().withAlpha(0.16f));
                }
            }
            c.line(left, base, right, base, t.textFaint.withAlpha(0.25f), 1.0f);
            c.polyline(line_, ink().lighter(0.25f * swing_), 1.9f);
        }
        if (mute_.shown() > 1.0) {
            const float w = 10.0f + 46.0f * mute_.place();      // the hand on the strings
            c.box({left, y - 16.0f, w, 32.0f}, t.warn.withAlpha(0.16f), 8.0f);
        }
        if (pickup_.shown() > 0.1) {
            const float x = plot.x + plot.w * placeOf(pickup_.shown() / 100.0);
            c.box({x - 5.0f, y - 17.0f, 10.0f, 34.0f}, t.raised.mix(t.lcd, 0.3f), 3.0f);
            for (int i = 0; i < 3; ++i) c.circle(x, y - 9.0f + 9.0f * static_cast<float>(i), 1.8f, t.textDim);
        }
        // The pick, pointed when it is hard.
        const float x = plot.x + plot.w * placeOf(pick), round = 9.0f - 6.0f * hardness_.place();
        c.box({x - 6.0f, y - 34.0f, 12.0f, 15.0f}, ink().withAlpha(0.9f), round * 0.6f);
        c.trapezoid(x - 6.0f, 6.0f, y - 22.0f, y - 22.0f, y - 20.0f, y - 11.0f, ink().withAlpha(0.9f));
        c.trapezoid(x, 6.0f, y - 22.0f, y - 22.0f, y - 11.0f, y - 20.0f, ink().withAlpha(0.9f));
        drawHandles(c, plot);
    }
    void layHandles(std::vector<Handle>& all) override {
        all.push_back({placeOf(position_.shown() / 100.0), 0.5f, {position_}});
        all.push_back({placeOf(pickup_.shown() / 100.0), 0.12f, {pickup_}});
    }
    void moveHandle(int handle, float x, float) override {
        const RectF plot = plotArea();
        const double along = static_cast<double>((x * plot.w - kEnds) / std::max(1.0f, plot.w - 2.0f * kEnds)) * 100.0;
        link_.change({{handle == 0 ? position_ : pickup_, along}});
    }

private:
    static constexpr float kEnds = 12.0f;
    float pickX() const noexcept { return static_cast<float>(position_.shown() / 100.0); }
    float placeOf(double along) const noexcept {
        const RectF plot = plotArea();
        return (kEnds + (plot.w - 2.0f * kEnds) * static_cast<float>(along)) / plot.w;
    }
    // An outline of what the string is mounted on.
    void drawBody(Canvas& c, RectF plot) const {
        const Theme& t = theme();
        const int kind = body_.choice();
        if (kind == 0) return;
        const float strength = 0.10f + 0.22f * amount_.place(), y = plot.cy(), x = plot.x + plot.w * 0.30f, r = plot.h * 0.42f;
        const Color wood = ink().mix(t.lcd, 1.0f - strength), edge = ink().withAlpha(0.35f + 0.3f * amount_.place());
        switch (kind) {
            case 1: case 5:                                 // guitar, bass: two bouts and the sound hole
                c.circle(x - r * 0.55f, y, r * 1.05f, wood);
                c.circle(x + r * 0.95f, y, r * 0.82f, wood);
                c.circle(x + r * 0.35f, y, r * (kind == 1 ? 0.36f : 0.26f), t.lcd, edge, 1.4f);
                break;
            case 2:                                         // harp: strings beside it
                for (int i = 0; i < 9; ++i) c.line(plot.x + plot.w * (0.12f + 0.09f * static_cast<float>(i)), plot.y, plot.x + plot.w * (0.12f + 0.09f * static_cast<float>(i)), plot.bottom(), wood.lighter(0.1f), 1.0f);
                break;
            case 3:                                         // koto: a long board with movable bridges
                c.box({plot.x + 4.0f, y - r * 0.7f, plot.w - 8.0f, r * 1.4f}, wood, r * 0.35f);
                for (int i = 0; i < 6; ++i) c.box({plot.x + plot.w * (0.28f + 0.1f * static_cast<float>(i)), y - r * 0.45f + 5.0f * static_cast<float>(i), 3.0f, 10.0f}, edge, 1.0f);
                break;
            case 4:                                         // shamisen: a square drum
                c.box({x - r * 0.9f, y - r * 0.85f, r * 1.8f, r * 1.7f}, wood, 9.0f);
                c.outline({x - r * 0.9f, y - r * 0.85f, r * 1.8f, r * 1.7f}, edge, 9.0f, 1.4f);
                break;
            default:                                        // music box: a cylinder with pins
                c.box({plot.x + plot.w * 0.18f, y - r * 0.75f, plot.w * 0.64f, r * 1.5f}, wood, 6.0f);
                for (int i = 0; i < 24; ++i) c.box({plot.x + plot.w * (0.21f + 0.075f * static_cast<float>(i % 8)), y - r * 0.55f + r * 0.5f * static_cast<float>((i * 7) % 5) * 0.5f, 3.0f, 3.0f}, edge, 1.0f);
                break;
        }
    }
    const Param position_, pickup_, strings_, body_, amount_, hardness_, mute_;
    float swing_ = 0.0f;
    double time_ = 0.0;
    Line line_;
};

}  // namespace

Body pluck(DeviceLink& link) {
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"String", "琴弦"}, 14);
    s.titleView(std::make_unique<ParamSegments>(link, link.param("strings"), std::vector<Caption>{}, Caption(), false), 164);
    s.picture(std::make_unique<StringPicture>(link), {90.0f, 150.0f, 320.0f});
    for (const char* p : {"position", "hardness", "noise", "pickup", "decay", "decay_key", "damping", "stiffness", "tension", "buzz", "chime"}) s.knob(p);
    s.knob("detune");
    s.usedWhile([p = link.param("strings")] { return p.choice() != 0; });
    auto& tone = body->section({"Body and damping", "琴体与止音"}, 6);
    tone.choice("body", 4);
    tone.knob("body_amount");
    tone.usedWhile([p = link.param("body")] { return p.choice() != 0; });
    for (const char* p : {"tone", "mute", "mute_velocity", "release"}) tone.knob(p);
    auto& voice = addVoiceSection(link, *body, 6, true);
    voice.knob("spread");
    return body;
}

}  // namespace bitlody::ui::bodies
