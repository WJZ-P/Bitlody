// How things move: a spring arrives where it should, without a jump that somebody could see, wherever that is.
#include "ui/Anim.h"

#include <catch_amalgamated.hpp>

#include <cmath>

using namespace bitlody::ui;

TEST_CASE("a spring arrives without a visible jump, also at positions far to the right") {
    for (const float to : {1.0f, 40.0f, 900.0f, 25000.0f, 600000.0f}) {
        INFO("to " << to);
        Spring s(to - 100.0f, 0.18f);
        s.set(to);
        float before = s;
        int frames = 0;
        for (float now = s; s.step(1.0 / 60.0) && frames < 600; ++frames) {
            before = now;                                    // where it was one frame ago
            now = s;
        }
        CHECK(static_cast<float>(s) == to);
        CHECK(std::abs(before - to) < 0.3f);
        CHECK(frames < 120);                                 // and it does not creep on for ever
    }
}
