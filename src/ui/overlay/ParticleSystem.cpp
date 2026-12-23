#include "ui/overlay/ParticleSystem.h"

#include <algorithm>
#include <cmath>

namespace bitlody::ui {

namespace {

constexpr float kSmall = 2.0f, kLarge = 4.0f;       // edge lengths in units
constexpr float kGrid = 0.5f;                       // squares move in little steps: that is what makes them look like pixels
constexpr int kMostPerArea = 150;                   // so that deleting a whole song still leaves room for others

}  // namespace

ParticleSystem::ParticleSystem(UiContext& context) : Particles(context) {
    id = "particles";
    setInterceptsMouseClicks(false, false);
}

float ParticleSystem::random() noexcept {
    seed_ ^= seed_ << 13;                           // xorshift: quality hardly matters here, speed and size do
    seed_ ^= seed_ >> 17;
    seed_ ^= seed_ << 5;
    return static_cast<float>(seed_ >> 8) / 16777216.0f;
}

ParticleSystem::Particle& ParticleSystem::add() {
    if (alive_ < kMost) return pool_[static_cast<std::size_t>(alive_++)];
    oldest_ = (oldest_ + 1) % kMost;                // full: the pool is reused in circles, which is close enough to oldest first
    return pool_[static_cast<std::size_t>(oldest_)];
}

// How many columns of squares fit into an area so that it is covered evenly without exceeding the budget.
int ParticleSystem::cells(RectF area, float& step) const noexcept {
    step = std::max(5.0f, std::sqrt(area.w * area.h / static_cast<float>(kMostPerArea)));
    return std::max(1, static_cast<int>(std::ceil(area.w / step)));
}

void ParticleSystem::sparkle(float x, float y, Color c, int count) {
    if (ui.reducedMotion || !isVisible()) return;
    for (int i = 0; i < std::clamp(count, 0, 40); ++i) {
        const float angle = random(-2.7f, -0.44f), speed = random(45.0f, 120.0f);      // a fan that points up
        Particle& p = add();
        p = {x + random(-2.0f, 2.0f), y + random(-2.0f, 2.0f), std::cos(angle) * speed, std::sin(angle) * speed, 210.0f, 1.6f, random() < 0.6f ? kSmall : kSmall + 1.0f, random(), 0.0f, random(0.32f, 0.55f), c.lighter(random(0.0f, 0.35f)), false};
    }
    requestFrame();
}

void ParticleSystem::crumble(RectF r, Color c) {
    if (ui.reducedMotion || !isVisible() || r.empty()) return;
    float step = 0;
    const int columns = cells(r, step), lines = std::max(1, static_cast<int>(std::ceil(r.h / step)));
    for (int row = 0; row < lines; ++row)
        for (int column = 0; column < columns; ++column) {
            const float x = r.x + (static_cast<float>(column) + random(0.2f, 0.8f)) * r.w / static_cast<float>(columns), y = r.y + (static_cast<float>(row) + random(0.2f, 0.8f)) * r.h / static_cast<float>(lines);
            Particle& p = add();
            // Falls apart from left to right, slightly outwards, and then down.
            const float late = (x - r.x) / r.w * 0.05f + random(0.0f, 0.03f);
            p = {x, y, (x - r.cx()) / std::max(40.0f, r.w) * 64.0f + random(-26.0f, 26.0f), random(-74.0f, 14.0f), 420.0f, 1.2f, random() < 0.5f ? kSmall + 1.0f : random() < 0.5f ? kLarge : kSmall, random(), -late, random(0.26f, 0.54f), c.mix(random() < 0.5f ? c.lighter(0.3f) : c.darker(0.2f), random()), false};
        }
    requestFrame();
}

void ParticleSystem::assemble(RectF r, Color c) {
    if (ui.reducedMotion || !isVisible() || r.empty()) return;
    float step = 0;
    const int columns = cells(r, step), lines = std::max(1, static_cast<int>(std::ceil(r.h / step)));
    for (int row = 0; row < lines; ++row)
        for (int column = 0; column < columns; ++column) {
            const float x = r.x + (static_cast<float>(column) + 0.5f) * r.w / static_cast<float>(columns), y = r.y + (static_cast<float>(row) + 0.5f) * r.h / static_cast<float>(lines);
            const float angle = random(0.0f, 6.2832f), reach = random(10.0f, 30.0f);
            Particle& p = add();
            p = {x, y, std::cos(angle) * reach, std::sin(angle) * reach - 6.0f, 0.0f, 0.0f, random() < 0.5f ? kSmall + 1.0f : kLarge, random(), -random(0.0f, 0.05f), random(0.13f, 0.19f), c.lighter(random(0.1f, 0.5f)), true};
        }
    requestFrame();
}

void ParticleSystem::trail(float x0, float y0, float x1, float y1, Color c) {
    if (ui.reducedMotion || !isVisible()) return;
    const float length = std::hypot(x1 - x0, y1 - y0);
    const int n = std::clamp(static_cast<int>(length / 7.0f), 1, 60);
    for (int i = 0; i < n; ++i) {
        const float t = (static_cast<float>(i) + random()) / static_cast<float>(n);
        Particle& p = add();
        p = {x0 + (x1 - x0) * t + random(-3.0f, 3.0f), y0 + (y1 - y0) * t + random(-3.0f, 3.0f), random(-6.0f, 6.0f), random(-4.0f, 10.0f), 14.0f, 1.0f, random() < 0.65f ? kSmall : kSmall + 1.0f, random(), 0.0f, random(0.28f, 0.6f), c.lighter(random(0.0f, 0.3f)), false};
    }
    requestFrame();
}

void ParticleSystem::tick(double seconds) {
    if (alive_ == 0) return;
    const float dt = static_cast<float>(seconds);
    if (ui.reducedMotion) alive_ = 0;               // switched on just now
    for (int i = 0; i < alive_;) {
        Particle& p = pool_[static_cast<std::size_t>(i)];
        p.age += dt;
        if (p.age >= p.life) {
            p = pool_[static_cast<std::size_t>(--alive_)];
            continue;
        }
        if (p.age > 0.0f && !p.homing) {
            const float keep = std::exp(-p.drag * dt);
            p.vx *= keep;
            p.vy = p.vy * keep + p.gravity * dt;
            p.x += p.vx * dt;
            p.y += p.vy * dt;
        }
        ++i;
    }
    if (oldest_ >= alive_) oldest_ = 0;
    requestFrame();                                 // once more after the last one, to wipe it off the screen
}

void ParticleSystem::draw(Canvas& c) {
    if (alive_ == 0) return;
    c.setSnap(false);
    for (int i = 0; i < alive_; ++i) {
        const Particle& p = pool_[static_cast<std::size_t>(i)];
        if (p.age < 0.0f && p.homing) continue;
        const float t = std::max(0.0f, p.age / p.life);
        float x = p.x, y = p.y, size = p.size, alpha = 0.0f;
        if (p.homing) {
            const float left = (1.0f - t) * (1.0f - t);
            x += p.vx * left;
            y += p.vy * left;
            alpha = std::min(1.0f, t * 3.0f) * (t > 0.75f ? (1.0f - t) * 4.0f : 1.0f);
        } else {
            alpha = t < 0.55f ? 1.0f : (1.0f - t) / 0.45f;      // full for a while, so that it reads as a square and not as smoke
            if (t > 0.7f) size = std::max(1.0f, size - 1.0f);
            if (std::fmod(p.spin + t * 3.0f, 1.0f) > 0.86f) alpha *= 0.55f;     // a twinkle now and then
        }
        const float left = std::round((x - size / 2) / kGrid) * kGrid, top = std::round((y - size / 2) / kGrid) * kGrid;
        c.rect({left, top, size, size}, p.color.fade(alpha));
    }
    c.setSnap(true);
}

}  // namespace bitlody::ui
