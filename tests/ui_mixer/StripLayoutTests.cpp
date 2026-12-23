// Where everything is inside of a strip, in all sizes the panel can have.
#include "ui/mixer/DeviceSlots.h"
#include "ui/mixer/SendBank.h"
#include "ui/mixer/StripLayout.h"

#include <catch_amalgamated.hpp>

#include <string>

using namespace bitlody::ui::mixer;

namespace {

// Everything in its place, from top to bottom, and nothing over the edge.
void check(const StripLayout& l) {
    int y = StripLayout::kHeader;
    const auto next = [&y](int top, int height) {
        CHECK(top >= y);
        y = top + height;
    };
    if (l.slotRows > 0) next(l.slotsY, l.slotRows * DeviceSlots::kPitch);
    if (l.sendsHeight > 0) next(l.sendsY, l.sendsHeight);
    if (l.panY >= 0) next(l.panY, StripLayout::kPan);
    next(l.faderY, l.faderHeight);
    next(l.levelY, StripLayout::kLevel);
    next(l.pillsY, StripLayout::kPills);
    if (l.outputY >= 0) next(l.outputY, StripLayout::kOutput);
    CHECK(y <= l.height);

    // The handle, the numbers, the marks and the bars stand side by side.
    CHECK(l.faderX >= 0);
    const int handleRight = l.faderX + l.faderWidth / 2 + 11;
    if (l.numbersX >= 0) CHECK(l.numbersX - 14 >= handleRight);
    CHECK(l.marksX >= (l.numbersX >= 0 ? l.numbersX : handleRight));
    CHECK(l.meterX >= l.marksX + 4);
    CHECK(l.meterX + 2 * l.barWidth + l.barGap <= l.width - 2);
}

}  // namespace

TEST_CASE("strips fit into every height") {
    for (const StripWidth size : {StripWidth::narrow, StripWidth::normal, StripWidth::wide})
        for (int returns = 0; returns <= 9; ++returns)
            for (int height = 150; height <= 1200; height += 7) {
                INFO("width " << widthOf(size) << ", height " << height << ", returns " << returns);
                const StripLayout l = layOutStrip(size, {height, returns, {}});
                CHECK(l.width == widthOf(size));
                CHECK(l.height == height);
                CHECK(l.faderHeight >= 85);
                check(l);
                check(masterLayout(l, false));
                check(masterLayout(l, true));
            }
}

TEST_CASE("parts go one after the other when it gets low, and come back in the same order") {
    int devices = 0;
    bool sends = false, pan = false, output = false;
    for (int height = 150; height <= 900; ++height) {
        INFO(height);
        const StripLayout l = layOutStrip(StripWidth::normal, {height, 2, {}});
        CHECK(l.slotRows >= devices);
        CHECK((l.sendsHeight > 0 || !sends));
        CHECK((l.panY >= 0 || !pan));
        CHECK((l.outputY >= 0 || !output));
        if (l.slotRows > 0) CHECK(l.panY >= 0);             // the pan stays longest
        if (l.sendsHeight > 0) CHECK(l.slotRows > 0);
        if (l.outputY >= 0) CHECK(l.sendsHeight > 0);
        devices = l.slotRows;
        sends = l.sendsHeight > 0;
        pan = l.panY >= 0;
        output = l.outputY >= 0;
    }
    CHECK(devices == 8);
    CHECK(output);
}

TEST_CASE("hidden parts give their room to the fader") {
    const StripLayout all = layOutStrip(StripWidth::normal, {353, 2, {}});
    CHECK(all.slotRows >= 2);
    CHECK(all.sendsHeight > 0);
    Parts few;
    few.devices = few.sends = false;
    const StripLayout less = layOutStrip(StripWidth::normal, {353, 2, few});
    CHECK(less.slotRows == 0);
    CHECK(less.sendsHeight == 0);
    CHECK(less.panY >= 0);
    CHECK(less.faderHeight > all.faderHeight + 60);
    Parts none;
    none.devices = none.sends = none.pan = none.output = false;
    const StripLayout bare = layOutStrip(StripWidth::narrow, {353, 2, none});
    CHECK(bare.panY < 0);
    CHECK(bare.outputY < 0);
    check(bare);
}

TEST_CASE("knobs for all returns have room, or the last place says how many are missing") {
    for (int width = 48; width <= 102; ++width)
        for (int returns = 0; returns <= 30; ++returns) {
            const int height = SendBank::heightFor(returns, width);
            CHECK(height > 0);
            CHECK(height <= 88);                            // never more than two rows
            CHECK(SendBank::heightFor(returns, width, true) >= height);
        }
}
