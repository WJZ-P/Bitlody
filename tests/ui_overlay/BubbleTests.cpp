// Tooltips, the value next to a knob, and the line of help in the status bar.
#include "Rig.h"

#include "ui/controls/Button.h"
#include "ui/overlay/Bubble.h"

using namespace bitlody;
using namespace bitlody::testing;

namespace {

struct BubbleRig : Rig {
    BubbleRig() : panel(add<Probe>(0, 0, 900, 560, "panel")), one(add<Probe>(240, 40, 60, 24, "one")), two(add<Probe>(310, 40, 60, 24, "two")), plain(add<Probe>(380, 40, 60, 24, "plain")) {
        one.tooltip = "Undo\tCtrl+Z\nTakes back the last step";
        two.tooltip = "Redo";
        panel.hint = "Drag to select";
        settle();
    }
    // The bubble that is showing, if one is.
    const Bubble* bubble() const {
        for (auto* child : overlay().getChildren())
            if (auto* b = dynamic_cast<const Bubble*>(child); b != nullptr && b->isVisible() && b->isShown()) return b;
        return nullptr;
    }
    RectF box() const { return bubble()->areaIn(root).inset(static_cast<float>(kShadowRoom)); }
    Probe& panel;
    Probe &one, &two, &plain;
};

}  // namespace

TEST_CASE("A tooltip appears when the pointer rests for half a second", "[overlay][tooltip]") {
    BubbleRig rig;
    rig.hover("one");
    CHECK(rig.settle() <= 2);                           // and waiting for it costs nothing
    CHECK(rig.bubble() == nullptr);
    CHECK(rig.overlay().wait() == Catch::Approx(0.5).margin(0.05));
    rig.sleepUntilDue();
    REQUIRE(rig.bubble() != nullptr);
    CHECK(rig.box().y > rig.one.areaIn(rig.root).bottom());
    CHECK(rig.box().cx() == Catch::Approx(rig.one.areaIn(rig.root).cx()).margin(1.0));
    rig.settle();
    CHECK(rig.overlay().wait() < 0.0);                  // stays without needing anything

    rig.input->move(400, 300);
    rig.frame();
    CHECK(rig.bubble() == nullptr);
    CHECK(rig.settle() > 0);
}

TEST_CASE("Moving on to the next button shows its tooltip almost at once", "[overlay][tooltip]") {
    BubbleRig rig;
    rig.hover("one");
    rig.frame();
    rig.sleepUntilDue();
    rig.settle();
    rig.hover("two");
    rig.frame();
    CHECK(rig.overlay().wait() < 0.1);
    rig.sleepUntilDue();
    REQUIRE(rig.bubble() != nullptr);
    CHECK(rig.box().cx() == Catch::Approx(rig.two.areaIn(rig.root).cx()).margin(1.0));
    rig.settle();

    rig.input->move(400, 300);                          // away for a while: the next one takes its time again
    rig.settle();
    rig.run(1.0);
    rig.hover("two");
    rig.frame();
    CHECK(rig.overlay().wait() > 0.4);
}

TEST_CASE("Pressing a button takes its tooltip away for as long as the pointer stays", "[overlay][tooltip]") {
    BubbleRig rig;
    rig.hover("one");
    rig.frame();
    rig.sleepUntilDue();
    REQUIRE(rig.bubble() != nullptr);
    rig.input->press(270, 50);
    rig.frame();
    CHECK(rig.bubble() == nullptr);
    rig.input->release(270, 50);
    rig.settle();
    rig.run(2.0);
    CHECK(rig.bubble() == nullptr);
    rig.hover("two");
    rig.run(0.8);
    CHECK(rig.bubble() != nullptr);
}

TEST_CASE("Tooltips are for things that explain themselves, not for whole editors", "[overlay][tooltip]") {
    BubbleRig rig;
    rig.input->move(400, 300);                          // the hint of the big panel belongs in the status bar
    rig.run(1.0);
    CHECK(rig.bubble() == nullptr);
    CHECK(rig.ui.hint == "Drag to select");
    rig.hover("plain");                                 // an area with a hint, such as the head of a track: the box would lie over the next one
    rig.plain.hint = "Double-click for zero";
    rig.run(1.0);
    CHECK(rig.bubble() == nullptr);
    CHECK(rig.ui.hint == "Double-click for zero");

    // A button does not get a box that repeats what is written on it.
    Button& export_ = rig.add<Button>(500, 40, 80, 26, Caption("Export"));
    export_.id = "export";
    rig.hover("export");
    rig.run(1.0);
    CHECK(rig.bubble() == nullptr);
    CHECK(rig.ui.hint == "Export");
    export_.hint = "Click to choose what to export";
    rig.run(1.0);
    CHECK(rig.bubble() != nullptr);
    export_.hint.clear();
    export_.setTip({"Writes the song to a file"});
    rig.run(1.0);
    CHECK(rig.bubble() != nullptr);
}

TEST_CASE("Tooltips can be switched off", "[overlay][tooltip]") {
    BubbleRig rig;
    rig.session.settings().set("ui.tooltips", false);
    rig.hover("one");
    rig.run(1.0);
    CHECK(rig.bubble() == nullptr);
    CHECK(rig.settle() == 0);
}

TEST_CASE("A tooltip goes when its view is deleted, and none appears during a drag or a menu", "[overlay][tooltip]") {
    BubbleRig rig;
    rig.hover("two");
    rig.run(0.8);
    REQUIRE(rig.bubble() != nullptr);
    rig.remove(rig.two);
    rig.frame();
    CHECK(rig.bubble() == nullptr);
    rig.settle();

    rig.hover("one");
    rig.run(0.8);
    REQUIRE(rig.bubble() != nullptr);
    rig.overlay().showMenu({item("A"), item("B")}, rig.one, rig.one.area());
    CHECK(rig.bubble() == nullptr);
    rig.run(1.0);
    CHECK(rig.bubble() == nullptr);
    rig.key("esc");
    rig.settle();

    // Opened by a key while the pointer stays where it is: nothing from below comes up, however long it rests there.
    rig.input->move(400, 300);
    rig.frame();
    rig.hover("one");
    rig.overlay().showMenu({item("A"), item("B")}, rig.plain, rig.plain.area());
    rig.run(2.0);
    CHECK(rig.bubble() == nullptr);
    rig.key("esc");
    rig.settle();

    rig.input->move(400, 300);
    rig.frame();
    rig.input->press(250, 50);
    rig.overlay().startDrag({"media", {}, "A", "", {}}, rig.one);
    rig.run(1.0);
    CHECK(rig.bubble() == nullptr);
    rig.input->release(400, 300);
}

TEST_CASE("Tooltips stay inside the window", "[overlay][tooltip]") {
    BubbleRig rig;
    Probe& corner = rig.add<Probe>(860, 570, 36, 24, "corner");
    corner.tooltip = "A rather long explanation of what this little thing in the corner of the window is good for";
    rig.hover("corner");
    rig.run(0.8);
    REQUIRE(rig.bubble() != nullptr);
    CHECK(rig.box().right() <= 900);
    CHECK(rig.box().bottom() <= 570);
    CHECK(rig.box().w <= 330);
}

// ------------------------------------------------------------------------------------------- values
TEST_CASE("The value of a knob shows while it is turned and lingers for a moment", "[overlay][value]") {
    BubbleRig rig;
    rig.overlay().showValue(rig.one, rig.one.area(), "-6.0 dB");
    rig.frame();
    REQUIRE(rig.bubble() != nullptr);
    CHECK(rig.box().bottom() <= rig.one.areaIn(rig.root).y);    // above, where the hand does not cover it
    rig.settle();
    const float width = rig.box().w;
    rig.overlay().showValue(rig.one, rig.one.area(), "-6.1 dB");
    rig.frame();
    CHECK(rig.box().w >= width);
    rig.overlay().showValue(rig.one, rig.one.area(), "0 dB");   // shorter: the box keeps its size and does not tremble
    rig.frame();
    CHECK(rig.box().w >= width);

    rig.overlay().hideValue();
    CHECK(rig.settle() <= 3);
    CHECK(rig.bubble() != nullptr);
    CHECK(rig.overlay().wait() == Catch::Approx(0.4).margin(0.05));
    rig.sleepUntilDue();
    CHECK(rig.bubble() == nullptr);
    CHECK(rig.settle() > 0);
    CHECK(rig.settle() == 0);
}

TEST_CASE("The value follows its owner and goes with it", "[overlay][value]") {
    BubbleRig rig;
    rig.overlay().showValue(rig.one, rig.one.area(), "50%");
    rig.settle();
    const float x = rig.box().cx();
    rig.one.setTopLeftPosition(440, 80);
    rig.ui.requestFrame();
    rig.frame();
    CHECK(rig.box().cx() == Catch::Approx(x + 200).margin(1.0));
    rig.remove(rig.one);
    rig.frame();
    CHECK(rig.bubble() == nullptr);
    rig.settle();
    rig.overlay().hideValue();                          // late, but harmless
    CHECK(rig.settle() <= 2);
}

TEST_CASE("Turning a knob keeps its tooltip away", "[overlay][value]") {
    BubbleRig rig;
    rig.hover("one");
    rig.run(0.8);
    REQUIRE(rig.bubble() != nullptr);
    rig.overlay().showValue(rig.one, rig.one.area(), "50%");
    rig.overlay().hideValue();
    rig.run(2.0);
    CHECK(rig.bubble() == nullptr);
}
