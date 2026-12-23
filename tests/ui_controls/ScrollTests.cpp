#include "Rig.h"

#include <cmath>
#include <memory>
#include <utility>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;
using Catch::Approx;

namespace {

// Nothing but a size.
class Sheet final : public View {
public:
    Sheet(UiContext& context, int w, int h) : View(context) { setSize(w, h); }
};

ScrollView& page(Rig& r, int contentHeight, int contentWidth = 300) {
    auto& v = r.add<ScrollView>(100, 100, 300, 200);
    v.setContent(std::make_unique<Sheet>(r.ui, contentWidth, contentHeight));
    return v;
}

float contentY(const ScrollView& v) { return static_cast<float>(v.content()->getY()) + v.content()->slideY; }

}  // namespace

TEST_CASE("the position glides and arrives exactly") {
    Scroller s;
    s.setExtent(1000.0, 200.0);
    CHECK(s.limit() == 800.0);
    s.moveTo(300.0, true);
    CHECK(s.target() == 300.0);
    CHECK(s.position() == Approx(0.0));
    double last = 0.0;
    int frames = 0;
    while (s.step(1.0 / 60.0)) {
        CHECK(s.position() >= last);             // no swinging
        CHECK(s.position() <= 300.0 + 1.0e-9);
        last = s.position();
        REQUIRE(++frames < 100);
    }
    CHECK(s.position() == 300.0);
    CHECK(frames > 5);
    CHECK(frames < 40);
    s.moveTo(5000.0, false);
    CHECK(s.position() == 800.0);
    s.moveBy(-10000.0, false);
    CHECK(s.position() == 0.0);
}

TEST_CASE("a long frame does not throw the position about") {
    Scroller s;
    s.setExtent(1.0e7, 200.0);
    s.moveTo(9.0e6, true);
    for (int i = 0; i < 100; ++i) {
        s.step(5.0);
        CHECK(s.position() >= 0.0);
        CHECK(s.position() <= 9.0e6 + 0.001);
    }
    CHECK(s.position() == 9.0e6);
}

TEST_CASE("revealing moves as little as possible") {
    Scroller s;
    s.setExtent(1000.0, 200.0);
    s.reveal(50.0, 70.0, 10.0, false);
    CHECK(s.position() == 0.0);                  // visible already
    s.reveal(300.0, 320.0, 10.0, false);
    CHECK(s.position() == 130.0);
    s.reveal(100.0, 120.0, 10.0, false);
    CHECK(s.position() == 90.0);
    s.reveal(400.0, 900.0, 10.0, false);         // larger than the view: its beginning
    CHECK(s.position() == 390.0);
}

TEST_CASE("the content becomes shorter") {
    Scroller s;
    s.setExtent(1000.0, 200.0);
    s.moveTo(800.0, false);
    s.setExtent(500.0, 200.0);
    CHECK(s.position() == 300.0);
    s.setExtent(100.0, 200.0);
    CHECK(s.position() == 0.0);
    CHECK_FALSE(s.canScroll());
}

TEST_CASE("wheels and trackpads") {
    juce::MouseWheelDetails w{};
    w.deltaY = 120.0f / 256.0f;
    CHECK(wheelDistance(w.deltaY, w) == Approx(70.0f));
    CHECK(wheelNotches(w) == Approx(1.0f));
    w.isReversed = true;                         // "natural" scrolling turns pages, not knobs
    CHECK(wheelDistance(w.deltaY, w) == Approx(70.0f));
    CHECK(wheelNotches(w) == Approx(-1.0f));
    w.isReversed = false;
    w.isSmooth = true;
    w.deltaY = 10.0f * 0.5f / 256.0f;            // ten points
    CHECK(wheelDistance(w.deltaY, w) == Approx(10.0f));
    CHECK(wheelNotches(w) == Approx(1.0f / 3.0f));
    w.deltaX = 0.5f;                             // Shift on a Mac
    CHECK(wheelNotches(w) > 1.0f);
    CHECK(wheelNotches(juce::MouseWheelDetails{}) == 0.0f);
}

TEST_CASE("the wheel scrolls the page") {
    Rig r;
    auto& v = page(r, 1000);
    std::vector<float> seen;
    v.onScroll = [&](RectF visible) { seen.push_back(visible.y); };
    r.settle();
    CHECK(seen.size() == 1);                     // once for the beginning
    r.wheel(v, 50, 50, -2.0f);
    r.settle();
    CHECK(v.visibleArea().y == Approx(140.0f));
    CHECK(contentY(v) == Approx(-140.0f));
    CHECK(seen.size() > 5);
    CHECK(seen.back() == Approx(140.0f));
    CHECK(r.isIdle());
    r.wheel(v, 50, 50, 100.0f);
    r.settle();
    CHECK(v.visibleArea().y == 0.0f);

    r.ui.reducedMotion = true;
    r.wheel(v, 50, 50, -1.0f);
    CHECK(v.visibleArea().y == Approx(70.0f));   // no gliding
    r.settle();
}

TEST_CASE("what does not scroll passes the wheel on") {
    Rig r;
    auto& v = page(r, 150);
    r.wheel(v, 50, 50, -1.0f);
    CHECK(r.root.wheels == 1);
    auto& longer = page(r, 1000);
    r.wheel(longer, 50, 50, -1.0f, kCommand);    // zoom
    CHECK(r.root.wheels == 2);
    r.wheel(longer, 50, 50, -1.0f, kShift);      // sideways, where there is nothing
    CHECK(longer.visibleArea().x == 0.0f);
    r.settle();
}

TEST_CASE("sideways") {
    Rig r;
    auto& v = r.add<ScrollView>(100, 100, 300, 200);
    v.horizontal = true;
    v.setContent(std::make_unique<Sheet>(r.ui, 1000, 150));
    CHECK(v.content()->getWidth() == 1000);
    r.wheel(v, 50, 50, -1.0f, kShift);
    r.settle();
    CHECK(v.visibleArea().x == Approx(70.0f));
    v.reveal({600.0f, 20.0f, 50.0f, 20.0f}, 10.0f, false);
    CHECK(v.visibleArea().x == Approx(360.0f));
}

TEST_CASE("the bar can be dragged and disappears on its own") {
    Rig r;
    auto& v = page(r, 1000);
    r.settle();
    r.hover(v, 150, 100);
    r.settle();
    r.press(v, 295, 10);                         // the thumb: 2 .. 41 of 196
    CHECK(v.visibleArea().y == 0.0f);
    r.drag(v, 295, 10 + 78);                     // half of the free 156.8
    r.frame();
    CHECK(v.visibleArea().y == Approx(400.0f).margin(8.0f));
    CHECK(v.isScrolling());
    r.drag(v, 400, 500);
    r.frame();
    CHECK(v.visibleArea().y == Approx(800.0f));
    r.release(v, 400, 500);
    r.input.move(800, 600);
    r.settle();
    CHECK(r.isIdle());

    r.hover(v, 150, 100);
    r.settle();
    r.click(v, 295, 20);                         // beside the thumb: it comes there
    r.settle();
    CHECK(v.visibleArea().y < 100.0f);
}

TEST_CASE("a hidden bar lets clicks through") {
    Rig r;
    auto& v = r.add<ScrollView>(100, 100, 300, 200);
    auto sheet = std::make_unique<View>(r.ui);
    sheet->setSize(300, 1000);
    auto button = std::make_unique<Button>(r.ui, Caption{"At the edge"});
    int clicks = 0;
    button->onClick = [&] { ++clicks; };
    button->setBounds(200, 10, 100, 26);
    sheet->addAndMakeVisible(*button);
    auto* content = sheet.get();
    v.setContent(std::move(sheet));
    r.settle();
    const auto at = r.root.getLocalPoint(content, juce::Point<float>(296.0f, 22.0f));
    r.input.click(at.x, at.y);
    CHECK(clicks == 1);
}

TEST_CASE("content that is laid out for the width") {
    Rig r;
    auto& v = r.add<ScrollView>(100, 100, 300, 200);
    int lines = 10;
    v.contentHeight = [&](int width) { return lines * (width > 200 ? 20 : 40); };
    v.setContent(std::make_unique<View>(r.ui));
    CHECK(v.content()->getWidth() == 300);
    CHECK(v.content()->getHeight() == 200);
    lines = 50;
    v.layOut();
    CHECK(v.content()->getHeight() == 1000);
    v.scrollTo(0, 500, false);
    v.setSize(150, 200);
    CHECK(v.content()->getWidth() == 150);
    CHECK(v.content()->getHeight() == 2000);
    lines = 2;
    v.layOut();
    CHECK(v.visibleArea().y == 0.0f);
}

TEST_CASE("the keyboard focus comes into view") {
    Rig r;
    auto& v = r.add<ScrollView>(100, 100, 300, 200);
    auto sheet = std::make_unique<View>(r.ui);
    sheet->setSize(300, 1000);
    auto field = std::make_unique<TextField>(r.ui);
    field->setBounds(10, 700, 100, 26);
    sheet->addAndMakeVisible(*field);
    v.setContent(std::move(sheet));
    r.settle();
    field->startTyping();
    r.settle();
    CHECK(v.visibleArea().y > 500.0f);
    CHECK(v.visibleArea().bottom() >= 726.0f);
    field->leaveFocus();
    CHECK(r.key(juce::KeyPress::pageDownKey) == false);
}

TEST_CASE("Page Up and Down") {
    Rig r;
    auto& v = page(r, 1000);
    CHECK(v.keyPressed(juce::KeyPress(juce::KeyPress::pageDownKey)));
    r.settle();
    CHECK(v.visibleArea().y == Approx(170.0f));
    CHECK(v.keyPressed(juce::KeyPress(juce::KeyPress::pageUpKey)));
    r.settle();
    CHECK(v.visibleArea().y == 0.0f);
    CHECK_FALSE(v.keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)));
}

TEST_CASE("text sits on whole pixels while it scrolls") {
    Rig r;
    r.scale = 1.5f;
    auto& v = page(r, 1000);
    r.settle();
    r.wheel(v, 50, 50, -1.0f);
    for (int i = 0; i < 12; ++i) {
        r.frame();
        const float pixels = contentY(v) * 1.5f;
        CHECK(pixels == Approx(std::round(pixels)).margin(0.01));
    }
    r.settle();
}
