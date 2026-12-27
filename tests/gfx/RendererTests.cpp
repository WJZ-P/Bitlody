#include "gfx/Canvas.h"
#include "gfx/SoftRenderer.h"

#include <juce_events/juce_events.h>

#include <catch_amalgamated.hpp>

using namespace bitlody::gfx;

namespace {
Color at(const Image& img, int x, int y) { return Color::unpack(img.at(x, y)); }
}  // namespace

TEST_CASE("assets load without errors") {
    const juce::ScopedJuceInitialiser_GUI init;
    Resources r;
    for (const auto& e : r.errors) FAIL_CHECK(e);
    CHECK(r.icons.has("play"));
    CHECK(r.icons.has("play.fill"));
    CHECK(r.icons.has("drum"));
    CHECK(r.icons.has("bitlody-note"));
    CHECK(r.icons.get("play", 32).valid());
    CHECK(r.icons.missing().empty());
}

TEST_CASE("text measures, elides and wraps") {
    const juce::ScopedJuceInitialiser_GUI init;
    Resources r;
    const Font f = fonts::body;
    CHECK(r.text.measure(f, "0123456789") == Catch::Approx(10 * r.text.measure(f, "0")).margin(0.01));
    CHECK(r.text.measure(f, "音乐") == Catch::Approx(2 * f.size).margin(0.5));
    CHECK(r.text.elide(f, "Hello", 1000) == "Hello");
    const auto cut = r.text.elide(f, "Hello wonderful world", 60);
    CHECK(r.text.measure(f, cut) <= 60);
    CHECK(cut.size() < 21);
    for (const auto& line : r.text.wrap(f, "one two three four five 轻软的像素动效很好看", 60)) CHECK(r.text.measure(f, line) <= 60);
    CHECK(r.text.wrap(f, "a\nb\n", 100).size() == 3);
    CHECK(r.text.wrap(f, "", 100).size() == 1);
}

TEST_CASE("the meter note keeps its colours, transparency and pixel scale in the UI") {
    const juce::ScopedJuceInitialiser_GUI init;
    Resources r;
    const Color background(3, 5, 7);
    for (int px : {16, 24, 32, 48, 64, 96, 192}) {
        INFO(px);
        DrawList list;
        list.reset(px, px, 2.0f, background);
        Canvas c(list, r);
        c.brand(0, 0, static_cast<float>(px) / 2);
        REQUIRE(list.quads.size() == 1);
        CHECK(list.quads[0].uv[2] == px);
        const Image image = renderToImage(list, r.atlas);
        CHECK(at(image, 0, 0) == background);
        int warm = 0, green = 0;
        for (int y = 0; y < px; ++y) {
            for (int x = 0; x < px; ++x) {
                const auto colour = at(image, x, y);
                if (y < px/2 && colour.r > 180 && colour.r > colour.b + 35) ++warm;
                if (y >= px/2 && colour.g > 160 && colour.g > colour.r + 30) ++green;
            }
        }
        CHECK(warm > px * px / 100);
        CHECK(green > px * px / 100);
    }
}

TEST_CASE("boxes are crisp, rounded and bordered") {
    const juce::ScopedJuceInitialiser_GUI init;
    Resources r;
    DrawList list;
    list.reset(80, 80, 2.0f, Color(0, 0, 0));
    Canvas c(list, r);
    c.rect({1, 1, 3, 2}, Color(255, 0, 0));
    BoxStyle box;
    box.fill = Color(0, 255, 0);
    box.radius = 4;
    box.border = Color(0, 0, 255);
    c.box({10, 10, 20, 20}, box);
    const Image img = renderToImage(list, r.atlas);
    CHECK(at(img, 2, 2) == Color(255, 0, 0));
    CHECK(at(img, 7, 5) == Color(255, 0, 0));
    CHECK(at(img, 8, 2) == Color(0, 0, 0));
    CHECK(at(img, 20, 20) == Color(0, 0, 0));          // outside the rounded corner
    CHECK(at(img, 40, 20) == Color(0, 0, 255));        // border
    CHECK(at(img, 40, 22) == Color(0, 255, 0));
    CHECK(at(img, 40, 40) == Color(0, 255, 0));
}

TEST_CASE("neighbouring trapezoids join without a seam") {
    const juce::ScopedJuceInitialiser_GUI init;
    Resources r;
    DrawList list;
    list.reset(60, 40, 1.0f, Color(0, 0, 0));
    Canvas c(list, r);
    c.trapezoid(5.3f, 10.4f, 5, 5, 30, 30, Color(255, 255, 255));
    c.trapezoid(15.7f, 20, 5, 5, 30, 30, Color(255, 255, 255));
    const Image img = renderToImage(list, r.atlas);
    for (int x = 6; x < 35; ++x) CHECK(at(img, x, 15) == Color(255, 255, 255));
}

TEST_CASE("pixel effects start and end clean") {
    const juce::ScopedJuceInitialiser_GUI init;
    Resources r;
    const auto covered = [&](float progress, float dissolve) {
        DrawList list;
        list.reset(120, 120, 1.0f, Color(0, 0, 0));
        Canvas c(list, r);
        if (dissolve >= 0) {
            c.setDissolve(dissolve);
            c.rect({0, 0, 120, 120}, Color(255, 255, 255));
        } else {
            c.wipe({0, 0, 120, 120}, progress, Color(255, 255, 255));
        }
        const Image img = renderToImage(list, r.atlas);
        return static_cast<double>(std::count(img.pixels.begin(), img.pixels.end(), 0xFFFFFFFFu)) / static_cast<double>(img.pixels.size());
    };
    CHECK(covered(0.0f, -1) == 1.0);
    CHECK(covered(1.0f, -1) == 0.0);
    CHECK(covered(0.5f, -1) == Catch::Approx(0.5).margin(0.1));
    CHECK(covered(0, 0.0f) == 1.0);
    CHECK(covered(0, 0.3f) == Catch::Approx(0.7).margin(0.05));
}
