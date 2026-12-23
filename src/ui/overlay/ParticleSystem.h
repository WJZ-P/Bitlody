#pragma once
// The implementation of Particles: up to 1,500 little squares in a fixed pool. Nothing is allocated after
// construction and nothing is drawn or asked for while the pool is empty. When it is full the oldest ones
// make room. With reducedMotion set, all calls do nothing.
#include "ui/Particles.h"

#include <array>
#include <cstdint>

namespace bitlody::ui {

class ParticleSystem final : public Particles {
public:
    static constexpr int kMost = 1500;

    explicit ParticleSystem(UiContext& context);

    void sparkle(float x, float y, Color c, int count) override;
    void crumble(RectF area, Color c) override;
    void assemble(RectF area, Color c) override;
    void trail(float x0, float y0, float x1, float y1, Color c) override;
    int count() const noexcept { return alive_; }

    void tick(double dt) override;
    void draw(Canvas& c) override;

private:
    struct Particle {
        float x, y, vx, vy;                 // centre in units, units per second
        float gravity, drag;                // units per second², share of the speed lost per second
        float size, spin;                   // edge length; phase of the twinkle
        float age, life;                    // seconds; negative age: waits
        Color color;
        bool homing;                        // flies to (x, y) from (x - vx, y - vy) instead of away from it
    };
    Particle& add();
    float random() noexcept;                // 0 <= r < 1
    float random(float from, float to) noexcept { return from + (to - from) * random(); }
    int cells(RectF area, float& step) const noexcept;

    std::array<Particle, kMost> pool_{};    // [0 .. alive_) are in use, in no particular order
    int alive_ = 0, oldest_ = 0;
    std::uint32_t seed_ = 0x9e3779b9u;
};

}  // namespace bitlody::ui
