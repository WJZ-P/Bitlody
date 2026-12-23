// Toasts: when they leave, when they stay, how they pile up, and their button.
#include "Rig.h"

#include "ui/Panels.h"

using namespace bitlody;
using namespace bitlody::testing;

namespace {

using Tone = Overlay::Tone;

struct ToastRig : Rig {
    ToastRig() : panel(add<Probe>(0, 0, 900, 600, "panel")) {
        ui.focused = &panel;
        settle();
    }
    std::vector<const View*> shown() const {
        std::vector<const View*> out;
        collect(overlay(), out);
        return out;
    }
    RectF box(std::size_t index) const { return shown().at(index)->areaIn(root).inset(static_cast<float>(kShadowRoom)); }     // the oldest first
    // The button at the right end of a toast.
    void press(std::size_t index) {
        const RectF b = box(index);
        input->click(b.right() - 24, b.cy());
    }
    Probe& panel;

private:
    static void collect(const juce::Component& parent, std::vector<const View*>& out) {
        for (auto* child : parent.getChildren()) {
            if (auto* t = dynamic_cast<const Toast*>(child); t != nullptr && t->isShown()) out.push_back(t);
            collect(*child, out);
        }
    }
};

}  // namespace

TEST_CASE("A toast comes, stays long enough to be read, and leaves", "[overlay][toast]") {
    ToastRig rig;
    rig.ui.overlay->toast("Exported", Tone::success);
    REQUIRE(rig.shown().size() == 1);
    CHECK(rig.settle() > 5);
    CHECK(rig.box(0).bottom() < 600 - metrics::statusBar);
    CHECK(rig.box(0).cx() == Catch::Approx(450).margin(1.0));
    CHECK(rig.overlay().wait() > 3.0);
    CHECK(rig.overlay().wait() < 4.1);
    rig.sleepUntilDue();
    CHECK(rig.shown().empty());
    CHECK(rig.settle() > 0);
    CHECK(rig.settle() == 0);
    CHECK(rig.overlay().wait() < 0);

    rig.ui.overlay->toast(std::string(200, 'x'), Tone::info);     // a long one stays longer
    rig.frame();
    CHECK(rig.overlay().wait() > 8.0);
    rig.ui.overlay->toast("", Tone::info);                        // nothing to say
    CHECK(rig.shown().size() == 1);
}

TEST_CASE("Toasts pile up, the newest at the bottom, and close ranks", "[overlay][toast]") {
    ToastRig rig;
    for (const char* text : {"One", "Two", "Three"}) {
        rig.ui.overlay->toast(text);
        rig.run(0.5);
    }
    REQUIRE(rig.shown().size() == 3);
    CHECK(rig.box(0).bottom() < rig.box(1).y);
    CHECK(rig.box(1).bottom() < rig.box(2).y);
    const float bottom = rig.box(2).bottom();

    const RectF middle = rig.box(1);
    rig.input->click(middle.cx(), middle.cy());                 // a click puts it away
    CHECK(rig.panel.log.empty());
    rig.input->move(10, 10);
    rig.settle();
    REQUIRE(rig.shown().size() == 2);
    CHECK(rig.box(1).bottom() == bottom);
    CHECK(rig.box(0).bottom() == Catch::Approx(middle.bottom()).margin(1.0));

    for (const char* text : {"Four", "Five", "Six", "Seven"}) rig.ui.overlay->toast(text);
    CHECK(rig.shown().size() == 4);                             // never more
}

TEST_CASE("The same message again counts instead of piling up", "[overlay][toast]") {
    ToastRig rig;
    rig.ui.overlay->toast("Nothing is selected", Tone::warning);
    rig.settle();
    rig.run(3.0);
    const double before = rig.overlay().wait();
    rig.ui.overlay->toast("Nothing is selected", Tone::warning);
    rig.frame();
    CHECK(rig.shown().size() == 1);
    CHECK(rig.overlay().wait() > before + 2.0);                 // and starts again
    rig.ui.overlay->toast("Nothing is selected", Tone::error);    // something else
    CHECK(rig.shown().size() == 2);
}

TEST_CASE("Toasts wait while the pointer rests on them; errors wait for a click", "[overlay][toast]") {
    ToastRig rig;
    rig.ui.overlay->toast("Read me");
    rig.settle();
    rig.input->move(rig.box(0).cx(), rig.box(0).cy());
    rig.settle();
    CHECK(rig.overlay().wait() < 0);
    rig.run(10.0);
    CHECK(rig.shown().size() == 1);
    rig.input->move(10, 10);
    rig.settle();
    CHECK(rig.overlay().wait() == Catch::Approx(2.0).margin(0.2));
    rig.sleepUntilDue();
    CHECK(rig.shown().empty());
    rig.settle();

    rig.ui.overlay->toast("The audio device is gone", Tone::error);
    rig.settle();
    CHECK(rig.overlay().wait() < 0);
    rig.run(20.0);
    CHECK(rig.shown().size() == 1);
    rig.input->click(rig.box(0).cx(), rig.box(0).cy());
    CHECK(rig.shown().empty());
}

TEST_CASE("The button of a toast runs its action once", "[overlay][toast]") {
    ToastRig rig;
    int undone = 0;
    rig.ui.overlay->toast("Track deleted", Tone::info, "Undo", [&] {
        ++undone;
        CHECK(rig.shown().empty());
    });
    rig.press(0);                                               // from its first moment
    CHECK(undone == 1);
    rig.settle();
    CHECK(rig.ui.focused == &rig.panel);                        // toasts never take the keyboard

    rig.ui.overlay->toast("Track deleted", Tone::info, "Undo", [&] { ++undone; });
    rig.settle();
    const RectF b = rig.box(0);
    rig.input->press(b.right() - 24, b.cy());                   // pressed, but thought better of it
    rig.input->drag(b.cx(), b.y - 80);
    rig.input->release(b.cx(), b.y - 80);
    CHECK(undone == 1);
    CHECK(rig.shown().size() == 1);
    rig.input->click(b.x + 20, b.cy());                         // beside the button: only goes away
    CHECK(undone == 1);
    CHECK(rig.shown().empty());
}

TEST_CASE("The action of a toast may show the next one, or a dialog", "[overlay][toast]") {
    ToastRig rig;
    rig.ui.overlay->toast("Deleted", Tone::info, "Undo", [&] {
        rig.ui.overlay->toast("Restored", Tone::success);
        rig.overlay().showDialog("Sure?", "", {});
    });
    rig.settle();
    rig.press(0);
    CHECK(rig.shown().size() == 1);
    CHECK(rig.overlay().isModal());
    rig.settle();
}

TEST_CASE("Toasts can be used while a dialog is open, and do not block the window", "[overlay][toast]") {
    ToastRig rig;
    int undone = 0;
    rig.ui.overlay->toast("Deleted", Tone::info, "Undo", [&] { ++undone; });
    rig.settle();
    rig.input->click(100, 100);
    CHECK(rig.panel.log == std::vector<std::string>{"down", "up"});
    rig.overlay().showDialog("Sure?", "", {});
    rig.settle();
    rig.press(0);
    CHECK(undone == 1);
    CHECK(rig.overlay().isModal());
}

TEST_CASE("Errors make room last, and toasts move with the window", "[overlay][toast]") {
    ToastRig rig;
    rig.ui.overlay->toast("Broken", Tone::error);
    for (const char* text : {"One", "Two", "Three", "Four"}) rig.ui.overlay->toast(text);
    REQUIRE(rig.shown().size() == 4);
    CHECK(dynamic_cast<const Toast*>(rig.shown().front())->isError());
    rig.settle();
    rig.root.setSize(600, 400);
    rig.layer->resize();
    rig.settle();
    CHECK(rig.box(3).bottom() < 400);
    CHECK(rig.box(3).cx() == Catch::Approx(300).margin(1.0));
}

TEST_CASE("Toasts lie above dialogs but never cover a menu", "[overlay][toast]") {
    ToastRig rig;
    int undone = 0;
    const auto say = [&] { rig.ui.overlay->toast("Deleted", Tone::info, "Undo", [&] { ++undone; }); };

    // A menu that reaches down to where the toast is: its rows stay within reach.
    say();
    rig.settle();
    const RectF toast = rig.box(0);
    std::vector<int> chosen;
    std::vector<MenuItem> rows;
    for (int i = 0; i < 20; ++i) rows.push_back(item("Row " + std::to_string(i), [&chosen, i] { chosen.push_back(i); }));
    rig.overlay().showContextMenu(rows, rig.panel, toast.cx() - 40, 590);
    rig.settle();
    int covering = -1;
    for (int i = 0; i < 20; ++i)
        if (const RectF r = rig.where("menu." + std::to_string(i)); r.contains(toast.cx(), toast.cy())) covering = i;
    REQUIRE(covering >= 0);
    rig.input->click(toast.cx(), toast.cy());
    CHECK(chosen == std::vector<int>{covering});
    rig.settle();
    REQUIRE(rig.shown().size() == 1);
    rig.press(0);                                                   // the menu is gone, so the toast can be used
    CHECK(undone == 1);
    rig.settle();

    // Below a dialog it could be read, but not used.
    rig.ui.overlay->showDialog("Question", "Really?", {{"Yes", DialogButton::Role::primary, {}}});
    rig.settle();
    say();
    rig.settle();
    rig.press(0);
    CHECK(undone == 2);
    say();
    rig.settle();

    // A menu in the dialog lies above both, and when the dialog has gone the toast is below everything again.
    auto* button = rig.find("dialog.0");
    REQUIRE(button != nullptr);
    rig.overlay().showContextMenu(rows, *button, toast.cx() - 40 - button->areaIn(rig.root).x, 590 - button->areaIn(rig.root).y);
    rig.settle();
    chosen.clear();
    rig.input->click(toast.cx(), toast.cy());
    CHECK(chosen.size() == 1);
    CHECK(undone == 2);
    rig.settle();
    rig.click("dialog.0");
    rig.settle();
    CHECK_FALSE(rig.overlay().isModal());
    rig.overlay().showContextMenu(rows, rig.panel, toast.cx() - 40, 590);
    rig.settle();
    chosen.clear();
    rig.input->click(toast.cx(), toast.cy());
    CHECK(chosen.size() == 1);
}
