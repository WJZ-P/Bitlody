// Dragging things from one view to another, across everything, including files from outside.
#include "Rig.h"

using namespace bitlody;
using namespace bitlody::testing;

namespace {

DragItem sample(const std::string& name) { return {"media", {{"media", 7}}, name, "waveform", Color(200, 120, 90)}; }

struct DragRig : Rig {
    DragRig() : panel(add<Probe>(0, 0, 900, 560, "panel")), source(add<Probe>(20, 40, 160, 24, "source")), shelf(add<Shelf>(300, 40, 200, 200, "shelf", "media")), other(add<Shelf>(600, 40, 200, 200, "other", "plugin")) {
        ui.focused = &panel;
        source.onDrag = [this](const juce::MouseEvent& e) {
            overlay().dragFrom(source, e, [this] {
                ++made;
                return sample("Kick 03.wav");
            });
        };
        settle();
    }
    void lift() {                       // takes it off its shelf and moves it a little
        input->press(60, 50);
        input->drag(64, 52);
        input->drag(80, 60);
    }
    Probe& panel;
    Probe& source;
    Shelf& shelf;
    Shelf& other;
    int made = 0;
};

}  // namespace

TEST_CASE("Something is dragged from one view and dropped on another", "[overlay][drag]") {
    DragRig rig;
    rig.input->press(60, 50);
    rig.input->drag(61, 51);
    CHECK(rig.overlay().dragging() == nullptr);         // a click that trembles is no drag
    CHECK(rig.made == 0);
    rig.input->drag(66, 52);
    REQUIRE(rig.overlay().dragging() != nullptr);
    CHECK(rig.overlay().dragging()->label == "Kick 03.wav");
    rig.input->drag(400, 100);
    CHECK(rig.made == 1);
    CHECK(rig.shelf.asked > 0);
    CHECK(rig.shelf.lastX == 100);                      // positions are local to the target
    CHECK(rig.shelf.lastY == 60);
    CHECK(rig.shelf.dropped.empty());
    rig.frame();
    CHECK(rig.ui.hint.find("Esc") != std::string::npos);

    rig.input->release(410, 110);
    CHECK(rig.overlay().dragging() == nullptr);
    CHECK(rig.shelf.dropped == std::vector<std::string>{"Kick 03.wav"});
    CHECK(rig.shelf.lastX == 110);
    CHECK(rig.shelf.left == 0);                         // it was dropped, it did not leave
    CHECK(rig.other.asked == 0);
    CHECK(rig.ui.focused == &rig.panel);
    CHECK(rig.particles().count() > 0);
    rig.settle();
    CHECK(rig.overlay().dragging() == nullptr);
}

TEST_CASE("Only what a target takes can be dropped there", "[overlay][drag]") {
    DragRig rig;
    rig.lift();
    rig.input->drag(700, 100);
    CHECK(rig.other.asked > 0);
    CHECK(rig.other.left == 0);
    rig.input->drag(450, 100);                          // on to the next one
    CHECK(rig.other.left == 1);
    rig.input->drag(550, 300);
    CHECK(rig.shelf.left == 1);
    rig.input->drag(700, 100);
    rig.run(0.2);
    rig.input->release(700, 100);
    CHECK(rig.other.dropped.empty());
    CHECK(rig.shelf.dropped.empty());
    CHECK(rig.other.left == 2);
    CHECK(rig.particles().count() == 0);
    CHECK(rig.settle() > 3);                            // it flies back
}

TEST_CASE("A target decides by position, and its parent takes what it leaves", "[overlay][drag]") {
    DragRig rig;
    Shelf inner(rig.ui, "inner", "media");
    inner.half = true;
    inner.setBounds(50, 50, 100, 100);                  // in the window: 350 .. 450
    rig.shelf.addAndMakeVisible(inner);
    rig.lift();
    rig.input->drag(420, 150);                          // right half: the inner one
    rig.input->release(420, 150);
    CHECK(inner.dropped.size() == 1);
    CHECK(rig.shelf.dropped.empty());
    rig.settle();
    rig.lift();
    rig.input->drag(370, 150);                          // left half: the one around it
    rig.input->release(370, 150);
    CHECK(inner.dropped.size() == 1);
    CHECK(rig.shelf.dropped.size() == 1);
    CHECK(inner.left == 1);
}

TEST_CASE("Esc cancels a drag, and the rest of that gesture does not start another one", "[overlay][drag]") {
    DragRig rig;
    rig.lift();
    rig.input->drag(400, 100);
    CHECK(rig.key("esc"));
    CHECK(rig.overlay().dragging() == nullptr);
    CHECK(rig.shelf.left == 1);
    CHECK(rig.ui.focused == &rig.panel);
    rig.frame();
    rig.input->drag(420, 110);                          // the button is still down
    CHECK(rig.overlay().dragging() == nullptr);
    rig.input->release(420, 110);
    CHECK(rig.shelf.dropped.empty());
    rig.settle();
    rig.lift();
    CHECK(rig.overlay().dragging() != nullptr);         // the next one works again
    rig.input->release(80, 60);
}

TEST_CASE("Keys do nothing else during a drag, and a second mouse button cancels it", "[overlay][drag]") {
    DragRig rig;
    rig.lift();
    rig.root.log.clear();
    CHECK(rig.key("space"));
    CHECK(rig.key("del"));
    CHECK(rig.root.log.empty());
    rig.input->drag(400, 100, juce::ModifierKeys(juce::ModifierKeys::rightButtonModifier | juce::ModifierKeys::leftButtonModifier));
    CHECK(rig.overlay().dragging() == nullptr);
    CHECK(rig.shelf.dropped.empty());
}

TEST_CASE("startDrag() with real mouse events: the gesture is followed across the window", "[overlay][drag]") {
    DragRig rig;
    rig.source.onDrag = nullptr;
    rig.input->press(60, 50);
    rig.overlay().startDrag(sample("Loop.wav"), rig.source);
    REQUIRE(rig.overlay().dragging() != nullptr);
    rig.overlay().startDrag(sample("Loop.wav"), rig.source);        // sources may call it again with every movement
    rig.overlay().dragMoved(400, 120);
    CHECK(rig.shelf.lastX == 100);
    rig.overlay().dragEnded(true);
    CHECK(rig.shelf.dropped == std::vector<std::string>{"Loop.wav"});
    rig.overlay().dragEnded(true);
    CHECK(rig.shelf.dropped.size() == 1);
}

TEST_CASE("A button that is released unnoticed ends the drag where the pointer turns up", "[overlay][drag]") {
    DragRig rig;
    rig.input->press(60, 50);
    rig.source.onDrag = nullptr;
    rig.overlay().startDrag(sample("Loop.wav"), rig.source);
    rig.frame();
    rig.input->release(400, 100);                       // the source does not tell the overlay
    CHECK(rig.shelf.dropped == std::vector<std::string>{"Loop.wav"});
    CHECK(rig.overlay().dragging() == nullptr);
}

TEST_CASE("Files from outside", "[overlay][drag]") {
    DragRig rig;
    rig.shelf.wants = "file";
    rig.overlay().startDrag({"file", {{"path", "/tmp/a.wav"}}, "a.wav", "file", {}}, rig.root);
    rig.overlay().dragMoved(350, 100);
    CHECK(rig.shelf.asked == 1);
    const auto lifted = rig.picture();
    rig.overlay().dragEnded(false);                     // left the window again
    CHECK(rig.shelf.left == 1);
    CHECK(rig.settle() <= 2);                           // nothing flies: the system shows what is being dragged

    rig.overlay().startDrag({"file", {{"path", "/tmp/a.wav"}}, "a.wav", "file", {}}, rig.root);
    CHECK(lifted.pixels == rig.picture().pixels);
    rig.input->move(350, 100);                          // the pointer moves without a button that we know of
    CHECK(rig.overlay().dragging() != nullptr);
    rig.overlay().dragMoved(360, 100);
    rig.overlay().dragEnded(true);
    CHECK(rig.shelf.dropped == std::vector<std::string>{"a.wav"});
}

TEST_CASE("Source and target may disappear during a drag", "[overlay][drag]") {
    DragRig rig;
    rig.lift();
    rig.input->drag(400, 100);
    rig.remove(rig.source);                             // a list that is rebuilt while something from it is in the air
    rig.settle();
    REQUIRE(rig.overlay().dragging() != nullptr);
    CHECK(rig.overlay().dragging()->label == "Kick 03.wav");
    rig.input->release(420, 100);
    CHECK(rig.shelf.dropped.size() == 1);
    CHECK(rig.overlay().dragging() == nullptr);
    rig.settle();

    DragRig second;
    second.lift();
    second.input->drag(400, 100);
    second.remove(second.shelf);
    second.input->release(400, 100);
    CHECK(second.overlay().dragging() == nullptr);
    second.settle();
}

TEST_CASE("A drop may start anything, even the next drag or the end of the target", "[overlay][drag]") {
    DragRig rig;
    rig.shelf.onDrop = [&] {
        CHECK(rig.overlay().dragging() == nullptr);
        rig.overlay().showDialog("Import", "How?", {});
    };
    rig.lift();
    rig.input->release(400, 100);
    CHECK(rig.overlay().isModal());
    rig.key("esc");
    rig.settle();
    rig.shelf.onDrop = [&] { rig.remove(rig.shelf); };
    rig.lift();
    rig.input->drag(400, 100);
    rig.input->release(400, 100);
    CHECK(rig.find("shelf") == nullptr);
    rig.settle();
}

TEST_CASE("Nothing can be dropped on the window behind a dialog", "[overlay][drag]") {
    DragRig rig;
    rig.shelf.wants = "file";
    rig.overlay().showDialog("Sure?", "", {});
    rig.overlay().startDrag({"file", {{"path", "/tmp/a.wav"}}, "a.wav", "file", {}}, rig.root);
    rig.overlay().dragMoved(350, 100);
    rig.overlay().dragEnded(true);
    CHECK(rig.shelf.asked == 0);
    CHECK(rig.shelf.dropped.empty());
    CHECK(rig.overlay().isModal());
}

TEST_CASE("A popup steps aside while something is dragged out of it, and closes when it has landed", "[overlay][drag]") {
    DragRig rig;
    const auto open = [&] {
        auto content = std::make_unique<Probe>(rig.ui, "content");
        content->setSize(200, 160);
        Probe* const from = content.get();
        content->onDrag = [&rig, from](const juce::MouseEvent& e) { rig.overlay().dragFrom(*from, e, [] { return sample("Hat.wav"); }); };
        rig.overlay().showPopup(std::move(content), rig.source, {250, 0, 10, 10});       // right over the shelf
        rig.settle();
        const RectF r = rig.where("content");
        rig.input->press(r.x + 20, r.y + 20);
        rig.input->drag(r.x + 40, r.y + 60);
        return r;
    };
    RectF r = open();
    CHECK(rig.find("popup")->opacity == 0.0f);
    CHECK(rig.shelf.asked > 0);                         // it is reached through the popup
    rig.input->drag(550, 400);
    rig.input->release(550, 400);                       // nowhere: the popup comes back
    CHECK(rig.overlay().isOpenFor(rig.source));
    rig.settle();
    CHECK(rig.find("popup")->opacity == 1.0f);
    rig.key("esc");
    rig.settle();

    r = open();
    rig.input->release(r.x + 40, r.y + 60);
    CHECK(rig.shelf.dropped == std::vector<std::string>{"Hat.wav"});
    CHECK_FALSE(rig.overlay().isOpenFor(rig.source));
}

TEST_CASE("The lifted thing follows with a little lag and rests when the pointer does", "[overlay][drag]") {
    DragRig rig;
    rig.lift();
    rig.settle();
    rig.input->drag(500, 400);
    rig.frame();
    CHECK(rig.settle() > 5);                            // on its way for a while
    const auto resting = rig.picture();
    rig.ui.requestFrame();
    rig.frame();
    CHECK(resting.pixels == rig.picture().pixels);
    rig.input->release(500, 400);
}
