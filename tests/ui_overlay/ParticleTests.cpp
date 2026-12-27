// The little squares, the Bitlody note and the cursor showing where the AI works.
#define BITLODY_NOALLOC_IMPLEMENTATION
#include "support/NoAlloc.h"

#include "Rig.h"

#include "ui/overlay/BrandMark.h"

#include <algorithm>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

constexpr Color kPink(240, 140, 170);

// Whether two pictures differ inside a rectangle.
bool differ(const gfx::Image& a, const gfx::Image& b, RectF r) {
    for (int y = static_cast<int>(r.y); y < static_cast<int>(r.bottom()); ++y)
        for (int x = static_cast<int>(r.x); x < static_cast<int>(r.right()); ++x)
            if (a.at(x, y) != b.at(x, y)) return true;
    return false;
}

}  // namespace

TEST_CASE("Particles fly, fade and leave nothing behind", "[overlay][particles]") {
    Rig rig;
    const auto before = rig.picture();
    rig.ui.particles->sparkle(300, 200, kPink);
    CHECK(rig.particles().count() == 6);
    rig.run(0.1);
    CHECK(differ(before, rig.picture(), {250, 150, 100, 100}));
    CHECK(rig.settle() < 60);                           // over within a second
    CHECK(rig.particles().count() == 0);
    CHECK(before.pixels == rig.picture().pixels);
    CHECK(rig.settle() == 0);

    rig.ui.particles->crumble({100, 100, 300, 60}, kPink);
    CHECK(rig.particles().count() > 20);
    CHECK(rig.settle() < 60);
    rig.ui.particles->assemble({100, 100, 300, 60}, kPink);
    CHECK(rig.particles().count() > 20);
    CHECK(rig.settle() < 30);                           // creating something should feel quick
    rig.ui.particles->trail(100, 100, 400, 300, kPink);
    CHECK(rig.particles().count() > 10);
    rig.settle();
    CHECK(rig.particles().count() == 0);
}

TEST_CASE("There are never more than 1,500 particles, however much is deleted", "[overlay][particles]") {
    Rig rig;
    rig.ui.particles->crumble({0, 0, 900, 600}, kPink);
    CHECK(rig.particles().count() <= 220);              // even the whole window takes only a part of them
    for (int i = 0; i < 40; ++i) {
        rig.ui.particles->crumble({static_cast<float>(i) * 20.0f, 100, 120, 80}, kPink);
        rig.ui.particles->sparkle(100, 100, kPink, 40);
    }
    CHECK(rig.particles().count() == ParticleSystem::kMost);
    rig.settle();
    rig.ui.particles->crumble({}, kPink);               // of nothing remains nothing
    rig.ui.particles->sparkle(10, 10, kPink, 0);
    CHECK(rig.particles().count() == 0);
}

TEST_CASE("Particles allocate nothing", "[overlay][particles]") {
    Rig rig;
    ParticleSystem& p = rig.particles();
    gfx::DrawList list;
    const auto draw = [&] {
        list.reset(900, 600, 1.0f, Color(0, 0, 0));
        gfx::Canvas canvas(list, resources());
        p.draw(canvas);
    };
    for (int i = 0; i < 40; ++i) p.sparkle(100, 100, kPink, 40);
    draw();                                             // the list grows once and keeps its size
    const NoAllocScope guard;
    for (int i = 0; i < 30; ++i) {
        p.sparkle(100, 100, kPink, 40);
        p.crumble({100, 100, 300, 60}, kPink);
        p.assemble({100, 100, 300, 60}, kPink);
        p.trail(0, 0, 300, 300, kPink);
        p.tick(1.0 / 60.0);
        draw();
    }
    CHECK(guard.count() == 0);
}

TEST_CASE("Without motion there are no particles", "[overlay][particles][motion]") {
    Rig rig;
    rig.ui.particles->sparkle(300, 200, kPink);
    rig.ui.reducedMotion = true;                        // those on their way vanish
    rig.frame();
    CHECK(rig.particles().count() == 0);
    rig.settle();
    rig.ui.particles->sparkle(300, 200, kPink);
    rig.ui.particles->crumble({0, 0, 100, 100}, kPink);
    rig.ui.particles->assemble({0, 0, 100, 100}, kPink);
    rig.ui.particles->trail(0, 0, 100, 100, kPink);
    CHECK(rig.particles().count() == 0);
    CHECK_FALSE(rig.frame());
}

// ------------------------------------------------------------------------------------------ the logo
TEST_CASE("The note keeps its activity signals at cursor, header and toolbar sizes with reduced motion", "[overlay][logo]") {
    using Mood = BrandMark::Mood;
    for (const int size : {16, 24, 32}) {
        INFO(size);
        Rig rig(160, 120);
        rig.ui.reducedMotion = true;
        auto& mark = rig.add<BrandMark>(20, 20, size, size);
        rig.settle();
        const auto idle = rig.picture();
        for (const auto mood : {Mood::listening, Mood::playing, Mood::recording, Mood::working, Mood::happy, Mood::sleeping}) {
            mark.setMood(mood);
            rig.settle();
            const auto withSignal = rig.picture();
            CHECK(differ(idle, withSignal, {20, 20, static_cast<float>(size), static_cast<float>(size)}));
            rig.run(0.4);
            CHECK(withSignal.pixels == rig.picture().pixels);
        }
    }
    const auto& missing = resources().icons.missing();
    CHECK(std::find(missing.begin(), missing.end(), "check") == missing.end());
}

TEST_CASE("The logo moves a few times per second and never when motion is unwanted", "[overlay][logo]") {
    BrandAnimation logo;
    using Mood = BrandAnimation::Mood;
    for (const auto mood : {Mood::idle, Mood::listening, Mood::playing, Mood::recording, Mood::working, Mood::happy}) {
        logo.setMood(mood);
        double now = 50.0;
        int steps = 0;
        while (now < 60.0) {
            const double wait = logo.step(now, false);
            REQUIRE(wait >= 0.0);
            now += std::max(wait, 0.001);
            ++steps;
        }
        CHECK(steps > 5);
        CHECK(steps <= 120);                            // at most 12 pictures per second
        CHECK(logo.step(now, true) < 0.0);
    }
    CHECK(logo.step(1000.0, false) > 0.0);               // after a long pause it goes on, without catching up
    logo.setMood(Mood::sleeping);
    CHECK(logo.step(1001.0, false) < 0.0);              // asleep, no timer
}

TEST_CASE("BrandMark: a view that asks for frames only when its picture changes", "[overlay][logo]") {
    Rig rig;
    BrandMark& logo = rig.add<BrandMark>(100, 100, 48, 48);
    CHECK(rig.settle() <= 2);
    const auto idle = rig.picture();
    CHECK(differ(idle, gfx::Image(900, 600, idle.at(0, 0)), {112, 112, 24, 24}));      // there it is, in the middle
    logo.setMood(BrandMark::Mood::sleeping);
    rig.settle();
    CHECK(differ(idle, rig.picture(), {112, 112, 24, 24}));
    CHECK(resources().errors.empty());
}

// ------------------------------------------------------------------------------- the cursor of the AI
TEST_CASE("The AI cursor glides to a place, says who works there, and leaves by itself", "[overlay][aicursor]") {
    Rig rig;
    AiCursor* const cursor = rig.ui.overlay->aiCursor();
    REQUIRE(cursor != nullptr);
    CHECK_FALSE(cursor->isVisible());
    CHECK_FALSE(cursor->isActive());
    const auto before = rig.picture();

    cursor->moveTo({100, 200, 200, 40}, "Claude");
    CHECK(cursor->isActive());
    rig.run(0.5);
    CHECK(differ(before, rig.picture(), {100, 180, 100, 24}));
    CHECK(differ(before, rig.picture(), {130, 180, 60, 24}));       // its name tag
    CHECK(rig.particles().count() == 0);
    cursor->moveTo({500, 400, 200, 40}, "Claude");
    rig.run(0.2);
    CHECK(rig.particles().count() > 0);                 // it leaves a trail
    rig.settle();                                       // sleeps between two pictures of the logo
    const auto there = rig.picture();
    CHECK(differ(before, there, {500, 380, 100, 24}));
    CHECK_FALSE(differ(before, there, {90, 170, 200, 60}));

    cursor->idle();
    rig.run(1.0);
    CHECK(cursor->isActive());
    rig.run(1.5);
    CHECK_FALSE(cursor->isActive());
    rig.settle();
    CHECK_FALSE(cursor->isVisible());
    CHECK(before.pixels == rig.picture().pixels);
}

TEST_CASE("The AI cursor stays inside the window, takes no input and can be sent away", "[overlay][aicursor]") {
    Rig rig;
    Probe& panel = rig.add<Probe>(0, 0, 900, 600, "panel");
    rig.settle();
    const auto before = rig.picture();
    AiCursor* const cursor = rig.ui.overlay->aiCursor();
    cursor->moveTo({880, 0, 60, 20}, "A very long name of somebody who works here, much too long for a tag of this kind");
    rig.run(0.6);
    const auto there = rig.picture();
    bool found = false;
    for (int x = 640; x < 900; ++x) found = found || there.at(x, 10) != before.at(x, 10);
    CHECK(found);
    rig.input->click(884, 10);
    CHECK(panel.log == std::vector<std::string>{"down", "up"});
    cursor->hide();
    CHECK_FALSE(cursor->isActive());
    cursor->hide();
    cursor->idle();
    rig.settle();
    CHECK(before.pixels == rig.picture().pixels);

    rig.ui.reducedMotion = true;
    cursor->moveTo({100, 200, 200, 40}, "");
    CHECK(rig.settle() <= 2);
    cursor->moveTo({400, 300, 200, 40}, "Claude");
    CHECK(rig.settle() <= 2);                           // simply there
    CHECK(differ(before, rig.picture(), {400, 280, 40, 24}));
}
