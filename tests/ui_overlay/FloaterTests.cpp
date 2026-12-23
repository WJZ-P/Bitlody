// Popups and dialogs: who gets the input, how they go away, who has the keyboard afterwards, and what happens
// when something they belong to disappears.
#include "Rig.h"

#include "ui/controls/Button.h"
#include "ui/controls/TextField.h"

using namespace bitlody;
using namespace bitlody::testing;

namespace {

using Role = DialogButton::Role;

struct FloaterRig : Rig {
    FloaterRig() : panel(add<Probe>(0, 0, 900, 560, "panel")), button(add<Probe>(40, 30, 80, 24, "button")) {
        ui.focused = &panel;
        settle();
    }
    // A popup below the button. The pointer stays valid until the popup is deleted.
    juce::Component::SafePointer<Probe> popup(View& owner, const std::string& name = "content", int w = 160, int h = 90) {
        auto content = std::make_unique<Probe>(ui, name);
        content->setSize(w, h);
        const juce::Component::SafePointer<Probe> out(content.get());
        overlay().showPopup(std::move(content), owner, owner.area());
        settle();
        return out;
    }
    std::vector<DialogButton> yesNo() {
        return {{"Cancel", Role::cancel, [this] { answers.push_back("cancel"); }}, {"Yes", Role::primary, [this] { answers.push_back("yes"); }}};
    }
    Probe& panel;
    Probe& button;
    std::vector<std::string> answers;
};

}  // namespace

// ------------------------------------------------------------------------------------------ popups
TEST_CASE("A popup shows a view below its owner and closes with a click outside", "[overlay][popup]") {
    FloaterRig rig;
    const auto content = rig.popup(rig.button);
    REQUIRE(content != nullptr);
    CHECK(rig.overlay().isOpenFor(rig.button));
    CHECK_FALSE(rig.overlay().isModal());
    const RectF at = rig.where("content");
    CHECK(at.y > rig.where("button").bottom());
    CHECK(at.y < rig.where("button").bottom() + 20);

    rig.click("content");
    CHECK(content->log == std::vector<std::string>{"down", "up"});
    rig.input->click(at.x - 3, at.cy());                // on the frame around the content: still inside
    CHECK(rig.overlay().isOpenFor(rig.button));

    rig.input->click(600, 400);
    CHECK_FALSE(rig.overlay().isOpenFor(rig.button));
    CHECK(rig.panel.log.empty());                       // the click only closed the popup
    rig.settle();
    CHECK(content == nullptr);
    CHECK(rig.ui.focused == &rig.panel);
    rig.input->click(600, 400);
    CHECK(rig.panel.log == std::vector<std::string>{"down", "up"});
}

TEST_CASE("Esc closes a popup; the other keys go on working as always", "[overlay][popup]") {
    FloaterRig rig;
    const auto content = rig.popup(rig.button);
    rig.root.log.clear();
    rig.key("space");
    CHECK(rig.root.log == std::vector<std::string>{"key " + juce::KeyPress(juce::KeyPress::spaceKey).getTextDescription().toStdString()});
    CHECK(rig.key("esc"));
    CHECK(rig.root.log.size() == 1);
    CHECK_FALSE(rig.overlay().isOpenFor(rig.button));
    rig.settle();
    CHECK(content == nullptr);
    CHECK(rig.ui.focused == &rig.panel);
}

TEST_CASE("A text field in a popup can be typed into at once, and one Esc closes it all", "[overlay][popup]") {
    FloaterRig rig;
    auto field = std::make_unique<TextField>(rig.ui);
    field->id = "field";
    field->setSize(180, 26);
    TextField* const text = field.get();
    rig.overlay().showPopup(std::move(field), rig.button, rig.button.area());
    CHECK(rig.ui.focused == text);
    rig.input->type("abc");
    CHECK(text->text() == "abc");
    rig.key("esc");
    CHECK_FALSE(rig.overlay().isOpenFor(rig.button));
    CHECK(rig.ui.focused == &rig.panel);
    rig.settle();
    CHECK(rig.find("field") == nullptr);
}

TEST_CASE("Tab goes round inside a popup", "[overlay][popup]") {
    FloaterRig rig;
    auto content = std::make_unique<Probe>(rig.ui, "content");
    content->setSize(200, 60);
    Button first(rig.ui, "One"), second(rig.ui, "Two");
    first.setBounds(10, 10, 80, 26);
    second.setBounds(100, 10, 80, 26);
    content->addAndMakeVisible(first);
    content->addAndMakeVisible(second);
    rig.overlay().showPopup(std::move(content), rig.button, rig.button.area());
    CHECK(rig.key("tab"));
    CHECK(rig.ui.focused == &first);
    CHECK(rig.key("tab"));
    CHECK(rig.ui.focused == &second);
    CHECK(rig.key("tab"));
    CHECK(rig.ui.focused == &first);
    rig.overlay().close();
    rig.settle();
}

TEST_CASE("A popup follows its content and its owner", "[overlay][popup]") {
    FloaterRig rig;
    Probe& low = rig.add<Probe>(700, 540, 80, 24, "low");
    const auto content = rig.popup(low);
    CHECK(rig.where("content").bottom() < 540);         // no room below
    CHECK(rig.where("content").right() <= 900);

    content->setSize(240, 200);                         // it unfolds something
    rig.settle();
    CHECK(rig.where("content").w == 240);
    CHECK(rig.where("content").bottom() < 540);
    CHECK(rig.where("content").bottom() > 520);

    low.setTopLeftPosition(300, 100);
    rig.root.setSize(700, 500);
    rig.layer->resize();
    rig.settle();
    CHECK(rig.where("content").y > 124);
    CHECK(rig.where("content").y < 144);
    CHECK(rig.overlay().isOpenFor(low));
}

TEST_CASE("A menu opened from a popup leaves the popup, a popup opened from a panel does not", "[overlay][popup]") {
    FloaterRig rig;
    const auto content = rig.popup(rig.button);
    std::string chosen;
    rig.overlay().showMenu({item("One", [&] { chosen = "one"; }), item("Two")}, *content, {10, 10, 40, 20});
    rig.settle();
    CHECK(rig.overlay().isOpenFor(*content));
    CHECK(rig.overlay().isOpenFor(rig.button));
    rig.click("menu.0");
    CHECK(chosen == "one");
    rig.settle();
    CHECK_FALSE(rig.overlay().isOpenFor(*content));
    CHECK(rig.overlay().isOpenFor(rig.button));

    rig.overlay().showMenu({item("One")}, *content, {10, 10, 40, 20});
    rig.key("esc");                                     // one after the other, the newest first
    CHECK(rig.overlay().isOpenFor(rig.button));
    rig.key("esc");
    CHECK_FALSE(rig.overlay().isOpenFor(rig.button));
    rig.settle();
    CHECK(rig.ui.focused == &rig.panel);

    const auto first = rig.popup(rig.button, "first");
    const auto second = rig.popup(rig.panel, "second");
    CHECK(first == nullptr);
    CHECK(second != nullptr);
}

TEST_CASE("Popups on popups close from the top", "[overlay][popup]") {
    FloaterRig rig;
    const auto outer = rig.popup(rig.button, "outer", 300, 200);
    const auto inner = rig.popup(*outer, "inner", 100, 60);
    REQUIRE(outer != nullptr);
    REQUIRE(inner != nullptr);
    rig.input->click(600, 500);
    rig.settle();
    CHECK(inner == nullptr);
    CHECK(outer != nullptr);
    CHECK(rig.overlay().isOpenFor(rig.button));

    const auto again = rig.popup(*outer, "again", 100, 60);
    rig.remove(rig.button);                             // everything that hangs on it goes, in any order
    rig.settle();
    CHECK(again == nullptr);
    CHECK(outer == nullptr);
    CHECK(rig.overlay().top() == nullptr);
}

TEST_CASE("A popup goes when its owner is deleted or hidden", "[overlay][popup]") {
    FloaterRig rig;
    auto content = rig.popup(rig.button);
    rig.remove(rig.button);
    rig.settle();
    CHECK(content == nullptr);

    Probe& box = rig.add<Probe>(200, 200, 300, 200, "box");
    Probe child(rig.ui, "child");
    child.setBounds(10, 10, 50, 20);
    box.addAndMakeVisible(child);
    content = rig.popup(child);
    REQUIRE(content != nullptr);
    box.setVisible(false);
    rig.ui.requestFrame();
    rig.settle();
    CHECK(content == nullptr);
}

TEST_CASE("The content of a popup may close it from its own handler", "[overlay][popup]") {
    FloaterRig rig;
    auto content = std::make_unique<Button>(rig.ui, "Done");
    content->id = "done";
    content->setSize(90, 26);
    int clicks = 0;
    content->onClick = [&] {
        ++clicks;
        rig.overlay().close();
    };
    rig.overlay().showPopup(std::move(content), rig.button, rig.button.area());
    rig.settle();
    rig.click("done");
    CHECK(clicks == 1);
    rig.settle();
    CHECK(rig.find("done") == nullptr);
}

TEST_CASE("The owner of a popup may be deleted by what the popup does", "[overlay][popup]") {
    FloaterRig rig;
    auto content = std::make_unique<Button>(rig.ui, "Delete it");
    content->id = "delete";
    content->setSize(90, 26);
    content->onClick = [&] { rig.remove(rig.button); };
    rig.overlay().showPopup(std::move(content), rig.button, rig.button.area());
    rig.settle();
    rig.click("delete");
    rig.settle();
    CHECK(rig.find("delete") == nullptr);
    CHECK(rig.overlay().top() == nullptr);
}

// ----------------------------------------------------------------------------------------- dialogs
TEST_CASE("A dialog keeps all input from the window below", "[overlay][dialog]") {
    FloaterRig rig;
    rig.overlay().showDialog("Close the song?", "It has changes that are not saved.", rig.yesNo());
    CHECK(rig.overlay().isModal());
    rig.root.log.clear();
    rig.input->click(20, 500);
    rig.input->wheel(20, 500, 0, -1);
    rig.key("space");
    rig.key("ctrl+z");
    rig.key("left");
    CHECK(rig.panel.log.empty());
    CHECK(rig.root.log.empty());
    CHECK(rig.overlay().isModal());                     // a click beside it is no answer
    CHECK(rig.answers.empty());
    rig.settle();                                       // and the little shake comes to rest

    rig.click("dialog.1");
    CHECK(rig.answers == std::vector<std::string>{"yes"});
    CHECK_FALSE(rig.overlay().isModal());
    rig.settle();
    CHECK(rig.find("dialog") == nullptr);
    CHECK(rig.ui.focused == &rig.panel);
}

TEST_CASE("Return presses the main button of a dialog, Esc the one that cancels", "[overlay][dialog]") {
    FloaterRig rig;
    rig.overlay().showDialog("Sure?", "", rig.yesNo());
    rig.key("enter");
    CHECK(rig.answers == std::vector<std::string>{"yes"});
    rig.settle();
    rig.overlay().showDialog("Sure?", "", rig.yesNo());
    rig.key("esc");
    CHECK(rig.answers == std::vector<std::string>{"yes", "cancel"});
    rig.settle();

    // Deleting something takes more than Return.
    rig.overlay().showDialog("Delete it?", "", {{"Cancel", Role::cancel, {}}, {"Delete", Role::danger, [&] { rig.answers.push_back("deleted"); }}});
    rig.key("enter");
    CHECK(rig.answers.size() == 2);
    CHECK(rig.overlay().isModal());
    rig.key("tab");
    rig.key("tab");
    rig.key("enter");
    CHECK(rig.answers.back() == "deleted");
    rig.settle();

    // Nothing to cancel: Esc does not answer for the user. With a single button there is no question.
    rig.overlay().showDialog("Which one?", "", {{"This", Role::normal, {}}, {"That", Role::normal, {}}});
    rig.key("esc");
    CHECK(rig.overlay().isModal());
    rig.overlay().close();
    rig.overlay().showDialog("Done", "All tracks are exported.", {});
    rig.key("esc");
    CHECK_FALSE(rig.overlay().isModal());
}

TEST_CASE("The action of a dialog may open the next one", "[overlay][dialog]") {
    FloaterRig rig;
    bool wasModal = true;
    rig.overlay().showDialog("First", "", {{"Next", Role::primary, [&] {
        wasModal = rig.overlay().isModal();
        rig.overlay().showDialog("Second", "", rig.yesNo());
    }}});
    rig.key("enter");
    CHECK_FALSE(wasModal);                              // the first one had closed
    CHECK(rig.overlay().isModal());
    rig.settle();
    rig.key("enter");
    CHECK(rig.answers == std::vector<std::string>{"yes"});
    rig.settle();
    CHECK(rig.ui.focused == &rig.panel);                // through both of them back to where the keyboard was
}

TEST_CASE("Asking for a text", "[overlay][dialog]") {
    FloaterRig rig;
    std::vector<std::string> names;
    const auto done = [&](std::string name) { names.push_back(std::move(name)); };
    rig.overlay().askText("Name of the preset", "Lead", done);
    rig.settle();
    rig.input->type("Warm lead");                       // the old name is selected and goes
    rig.key("enter");
    CHECK(names == std::vector<std::string>{"Warm lead"});
    rig.settle();

    rig.overlay().askText("Name of the preset", "Lead", done);
    rig.click("dialog.1");
    CHECK(names == std::vector<std::string>{"Warm lead", "Lead"});
    rig.settle();
    rig.overlay().askText("Name of the preset", "Lead", done);
    rig.input->type("X");
    rig.key("esc");
    CHECK(names.size() == 2);
    CHECK_FALSE(rig.overlay().isModal());
    rig.settle();
    CHECK(rig.ui.focused == &rig.panel);
}

TEST_CASE("A dialog shows a view of the caller, which is still there when the action runs", "[overlay][dialog]") {
    FloaterRig rig;
    auto content = std::make_unique<Probe>(rig.ui, "content");
    content->setSize(500, 120);
    const juce::Component::SafePointer<Probe> view(content.get());
    bool alive = false;
    rig.overlay().showDialog("Settings", std::move(content), {{"OK", Role::primary, [&] { alive = view != nullptr; }}});
    rig.settle();
    CHECK(rig.where("content").w == 500);
    CHECK(rig.where("dialog").contains(rig.where("content").x, rig.where("content").bottom()));
    CHECK(rig.where("dialog.0").y > rig.where("content").bottom());
    rig.key("enter");
    CHECK(alive);
    rig.settle();
    CHECK(view == nullptr);
}

TEST_CASE("A menu inside a dialog works, and leaves the dialog", "[overlay][dialog]") {
    FloaterRig rig;
    auto content = std::make_unique<Probe>(rig.ui, "content");
    content->setSize(200, 40);
    Probe* const list = content.get();
    int chosen = 0;
    content->onDown = [&, list](const juce::MouseEvent&) { rig.overlay().showMenu({item("44.1 kHz"), item("48 kHz", [&] { ++chosen; })}, *list, list->area()); };
    rig.overlay().showDialog("Export", std::move(content), rig.yesNo());
    rig.settle();
    rig.click("content");
    rig.settle();
    rig.click("menu.1");
    CHECK(chosen == 1);
    CHECK(rig.overlay().isModal());
    rig.key("esc");
    CHECK(rig.answers == std::vector<std::string>{"cancel"});
}

TEST_CASE("A dialog over a popup: afterwards the popup goes on", "[overlay][dialog]") {
    FloaterRig rig;
    const auto content = rig.popup(rig.button);
    rig.overlay().showDialog("Replace it?", "", rig.yesNo());
    rig.settle();
    CHECK(rig.overlay().isOpenFor(rig.button));
    rig.key("enter");
    rig.settle();
    CHECK(content != nullptr);
    rig.key("esc");
    rig.settle();
    CHECK(content == nullptr);
    CHECK(rig.ui.focused == &rig.panel);
}

TEST_CASE("Overlay::close() takes the topmost thing away without running anything", "[overlay][dialog]") {
    FloaterRig rig;
    const auto content = rig.popup(rig.button);
    rig.overlay().showDialog("Sure?", "", rig.yesNo());
    rig.overlay().close();
    CHECK_FALSE(rig.overlay().isModal());
    CHECK(rig.overlay().isOpenFor(rig.button));
    rig.overlay().close();
    CHECK_FALSE(rig.overlay().isOpenFor(rig.button));
    rig.overlay().close();                              // nothing is open: nothing happens
    CHECK(rig.answers.empty());
    rig.settle();
    CHECK(content == nullptr);
}

TEST_CASE("Dialogs stay inside a small window and wrap long messages", "[overlay][dialog]") {
    Rig rig(420, 300);
    std::string message;
    for (int i = 0; i < 20; ++i) message += "This sentence has to be broken into lines. ";
    rig.overlay().showDialog("A long story", message, {});
    rig.settle();
    const RectF box = rig.where("dialog").inset(static_cast<float>(kShadowRoom));
    CHECK(box.y >= 0);
    CHECK(box.w < 480);
    CHECK(box.x + box.w / 2 == Catch::Approx(210).margin(1.0));
}

TEST_CASE("With less motion everything is there and gone at once", "[overlay][motion]") {
    FloaterRig rig;
    rig.ui.reducedMotion = true;
    const auto content = rig.popup(rig.button);
    CHECK(rig.settle() == 0);
    rig.overlay().close();
    rig.frame();
    rig.frame();
    CHECK(content == nullptr);
    rig.overlay().showDialog("Sure?", "", rig.yesNo());
    CHECK(rig.settle() <= 2);
    CHECK(rig.find("dialog")->opacity == 1.0f);
    rig.input->click(20, 500);                          // no shaking either
    CHECK(rig.settle() <= 1);
    CHECK(rig.find("dialog")->slideX == 0.0f);
}
