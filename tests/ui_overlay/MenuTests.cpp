// Menus: with the mouse, with the keyboard, submenus, menu bars, and what happens when things disappear.
#include "Rig.h"

#include <algorithm>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

struct MenuRig : Rig {
    MenuRig() : panel(add<Probe>(0, 0, 900, 560, "panel")), button(add<Probe>(40, 30, 80, 24, "button")) {
        ui.focused = &panel;
        settle();
    }
    std::vector<MenuItem> usual() {
        std::vector<MenuItem> m;
        m.push_back(item("Cut", chooses("cut")));
        m.push_back(item("Copy", chooses("copy")));
        m.push_back(MenuItem::line());
        m.push_back(item("Colour", {}, {item("Red", chooses("red")), item("Green", chooses("green")), item("More", {}, {item("Teal", chooses("teal"))})}));
        m.push_back(item("Locked", chooses("locked")));
        m.back().enabled = false;
        m.push_back(item("Delete", chooses("delete")));
        m.back().danger = true;
        return m;
    }
    std::function<void()> chooses(const std::string& what) { return [this, what] { chosen.push_back(what); }; }
    void open() {
        overlay().showMenu(usual(), button, button.area());
        settle();
    }
    bool isOpen() const { return find("menu") != nullptr && overlay().top() != nullptr; }
    Probe& panel;
    Probe& button;
    std::vector<std::string> chosen;
};

}  // namespace

TEST_CASE("A click on an item runs it after the menu has closed", "[overlay][menu]") {
    MenuRig rig;
    bool stillOpen = true;
    auto items = rig.usual();
    items[1].action = [&] { stillOpen = rig.overlay().top() != nullptr; };
    rig.overlay().showMenu(std::move(items), rig.button, rig.button.area());
    CHECK(rig.overlay().isOpenFor(rig.button));
    rig.settle();
    CHECK(rig.where("menu.0").y > rig.where("button").bottom());
    rig.click("menu.1");
    CHECK_FALSE(stillOpen);
    CHECK_FALSE(rig.overlay().isOpenFor(rig.button));
    CHECK(rig.panel.log.empty());           // nothing of this reached the panel below
    rig.settle();
    CHECK(rig.find("menu") == nullptr);
    CHECK(rig.ui.focused == &rig.panel);    // the keyboard is back where it was
}

TEST_CASE("A menu can be used from its very first moment", "[overlay][menu]") {
    MenuRig rig;
    rig.overlay().showMenu(rig.usual(), rig.button, rig.button.area());
    rig.click("menu.0");                    // no frame in between
    CHECK(rig.chosen == std::vector<std::string>{"cut"});
}

TEST_CASE("Clicks outside only close the menu", "[overlay][menu]") {
    MenuRig rig;
    rig.open();
    rig.input->click(700, 400);
    CHECK_FALSE(rig.isOpen());
    CHECK(rig.panel.log.empty());
    CHECK(rig.chosen.empty());
    rig.input->click(700, 400);             // the next one is for the panel again, even while the menu is still fading
    CHECK(rig.panel.log == std::vector<std::string>{"down", "up"});
}

TEST_CASE("Separators and greyed out items cannot be chosen", "[overlay][menu]") {
    MenuRig rig;
    rig.open();
    CHECK(rig.find("menu.2") == nullptr);
    rig.click("menu.4");
    CHECK(rig.isOpen());
    CHECK(rig.chosen.empty());
    rig.click("menu.5");
    CHECK(rig.chosen == std::vector<std::string>{"delete"});
}

TEST_CASE("Press, drag to an item and release", "[overlay][menu]") {
    MenuRig rig;
    rig.button.onDown = [&](const juce::MouseEvent&) { rig.overlay().showMenu(rig.usual(), rig.button, rig.button.area()); };
    const RectF b = rig.where("button");
    rig.input->press(b.cx(), b.cy());
    rig.settle();
    SECTION("over an item") {
        const RectF r = rig.where("menu.1");
        rig.input->drag(b.cx(), b.cy() + 20);
        rig.input->drag(r.cx(), r.cy());
        rig.input->release(r.cx(), r.cy());
        CHECK(rig.chosen == std::vector<std::string>{"copy"});
        CHECK_FALSE(rig.isOpen());
    }
    SECTION("where it began: a click, the menu stays") {
        rig.input->release(b.cx(), b.cy());
        CHECK(rig.isOpen());
        CHECK(rig.chosen.empty());
        rig.click("menu.0");
        CHECK(rig.chosen == std::vector<std::string>{"cut"});
    }
    SECTION("somewhere else: that was a no") {
        rig.input->drag(600, 400);
        rig.input->release(600, 400);
        CHECK_FALSE(rig.isOpen());
        CHECK(rig.chosen.empty());
    }
}

TEST_CASE("A context menu does not choose what comes up below the pointer", "[overlay][menu]") {
    MenuRig rig;
    // Near the lower right corner the menu lies above and to the left, right below the pointer.
    rig.input->move(890, 555);
    rig.overlay().showContextMenu(rig.usual(), rig.panel, 890, 555);
    rig.settle();
    rig.input->release(890, 555);
    CHECK(rig.isOpen());
    CHECK(rig.chosen.empty());
    const RectF menu = rig.where("menu");
    CHECK(menu.right() - kShadowRoom <= 894.0f);
    CHECK(menu.bottom() - kShadowRoom <= 594.0f);
}

TEST_CASE("Submenus open after a moment, or at once with a click", "[overlay][menu]") {
    MenuRig rig;
    rig.open();
    rig.hover("menu.3");
    CHECK(rig.find("menu.3.0") == nullptr);
    rig.run(0.2);
    REQUIRE(rig.find("menu.3.0") != nullptr);
    rig.settle();
    rig.click("menu.3.1");
    CHECK(rig.chosen == std::vector<std::string>{"green"});

    rig.open();
    rig.click("menu.3");
    CHECK(rig.find("menu.3.0") != nullptr);
    CHECK(rig.chosen.size() == 1);
}

TEST_CASE("On the way to a submenu other rows can be crossed", "[overlay][menu]") {
    MenuRig rig;
    std::vector<MenuItem> many;
    for (int i = 0; i < 8; ++i) many.push_back(item("Item " + std::to_string(i), rig.chooses("item")));
    std::vector<MenuItem> deep;
    for (int i = 0; i < 12; ++i) deep.push_back(item("Deep " + std::to_string(i), rig.chooses("deep " + std::to_string(i))));
    many[1].submenu = deep;
    rig.overlay().showMenu(std::move(many), rig.button, rig.button.area());
    rig.settle();
    rig.hover("menu.1");
    rig.run(0.2);
    REQUIRE(rig.find("menu.1.0") != nullptr);

    SECTION("straight towards it") {
        const RectF row = rig.where("menu.1"), goal = rig.where("menu.1.6");
        for (int i = 1; i <= 10; ++i) {
            const float t = static_cast<float>(i) / 10.0f;
            rig.input->move(row.cx() + (goal.cx() - row.cx()) * t, row.cy() + (goal.cy() - row.cy()) * t);
            rig.frame();
        }
        REQUIRE(rig.find("menu.1.6") != nullptr);
        rig.click("menu.1.6");
        CHECK(rig.chosen == std::vector<std::string>{"deep 6"});
    }
    SECTION("stopping on another row means that row") {
        const RectF row = rig.where("menu.1");
        rig.input->move(row.cx() + 12, row.cy() + 2);
        rig.input->move(row.cx() + 30, row.cy() + 27);
        rig.run(0.05);
        CHECK(rig.find("menu.1.0") != nullptr);
        rig.run(0.5);
        CHECK(rig.find("menu.1.0") == nullptr);
    }
    SECTION("straight down closes it at once") {
        rig.hover("menu.4");
        rig.settle();
        CHECK(rig.find("menu.1.0") == nullptr);
    }
}

TEST_CASE("Menus with the keyboard", "[overlay][menu]") {
    MenuRig rig;
    rig.open();
    CHECK(rig.key("down"));                 // Cut
    CHECK(rig.key("down"));                 // Copy
    CHECK(rig.key("enter"));
    CHECK(rig.chosen == std::vector<std::string>{"copy"});
    CHECK_FALSE(rig.isOpen());

    rig.open();
    rig.key("up");                          // from the end: Delete
    rig.key("up");                          // over the greyed out one to Colour
    rig.key("right");
    REQUIRE(rig.find("menu.3.0") != nullptr);
    rig.key("down");
    rig.key("down");
    rig.key("right");                       // More > Teal
    rig.key("enter");
    CHECK(rig.chosen.back() == "teal");

    rig.open();
    rig.key("end");
    rig.key("home");
    rig.key("up");                          // around the end
    rig.key("enter");
    CHECK(rig.chosen.back() == "delete");
    CHECK(rig.panel.log.empty());
}

TEST_CASE("Esc closes one level after the other", "[overlay][menu]") {
    MenuRig rig;
    rig.open();
    rig.key("end");
    rig.key("up");
    rig.key("right");
    rig.settle();
    REQUIRE(rig.find("menu.3.0") != nullptr);
    rig.key("esc");
    rig.settle();
    CHECK(rig.find("menu.3.0") == nullptr);
    CHECK(rig.isOpen());
    rig.key("esc");
    CHECK_FALSE(rig.isOpen());
    CHECK(rig.ui.focused == &rig.panel);
    CHECK(rig.chosen.empty());
}

TEST_CASE("Typing the beginning of an item selects it", "[overlay][menu]") {
    MenuRig rig;
    std::vector<MenuItem> items = {item("Square Lead", rig.chooses("square")), item("Saw", rig.chooses("saw")), item("Sine Bass", rig.chooses("sine")), item("静音轨道", rig.chooses("mute")), item("量化", rig.chooses("quantize"))};
    const auto type = [&](const std::string& text) {
        rig.overlay().showMenu(items, rig.button, rig.button.area());
        rig.type(text);
        rig.key("enter");
        rig.settle();
        return rig.chosen.empty() ? std::string() : rig.chosen.back();
    };
    CHECK(type("si") == "sine");
    CHECK(type("ss") == "saw");             // the same letter steps on
    CHECK(type("square l") == "square");    // a space inside a word belongs to it
    CHECK(type("jy") == "mute");            // initials of the pinyin
    CHECK(type("liang") == "quantize");
}

TEST_CASE("Space still starts and stops the song while a menu is open", "[overlay][menu]") {
    MenuRig rig;
    rig.open();
    CHECK_FALSE(rig.key("space"));
    CHECK(rig.isOpen());
    CHECK(rig.root.log.back() == "key spacebar");
}

TEST_CASE("Long menus scroll and stay inside the window", "[overlay][menu]") {
    MenuRig rig;
    std::vector<MenuItem> items;
    for (int i = 0; i < 80; ++i) items.push_back(item("Preset " + std::to_string(i), rig.chooses(std::to_string(i))));
    SECTION("with the wheel") {
        rig.overlay().showMenu(items, rig.button, rig.button.area());
        rig.settle();
        const RectF menu = rig.where("menu");
        CHECK(menu.y + kShadowRoom >= 0.0f);
        CHECK(menu.bottom() - kShadowRoom <= 600.0f);
        const float before = rig.where("menu.4").y;
        rig.input->wheel(80, 200, 0, -120.0f / 512.0f);
        rig.settle();
        CHECK(rig.where("menu.4").y == Catch::Approx(before - 48.0f).margin(1.0));
        rig.input->wheel(80, 200, 0, 50.0f);            // not beyond the beginning
        rig.settle();
        CHECK(rig.where("menu.4").y == before);
    }
    SECTION("with the keyboard") {
        rig.overlay().showMenu(items, rig.button, rig.button.area());
        rig.key("end");
        rig.settle();
        const RectF row = rig.where("menu.79");
        CHECK(row.bottom() <= 600.0f - kWindowMargin);
        rig.key("enter");
        CHECK(rig.chosen == std::vector<std::string>{"79"});
    }
    SECTION("the current choice is in view from the start, and the arrows begin there") {
        items[60].checked = true;
        rig.overlay().showMenu(items, rig.button, rig.button.area());
        rig.settle();
        CHECK(rig.where("menu.60").bottom() <= 600.0f - kWindowMargin);
        CHECK(rig.where("menu.60").y >= 0.0f);
        rig.key("down");
        rig.key("down");
        rig.key("enter");
        CHECK(rig.chosen == std::vector<std::string>{"61"});
    }
    SECTION("resting on the arrow at the end") {
        rig.overlay().showMenu(items, rig.button, rig.button.area());
        rig.settle();
        const RectF menu = rig.where("menu");
        const float before = rig.where("menu.0").y;
        rig.input->move(menu.cx(), menu.bottom() - kShadowRoom - 6);
        rig.run(0.5);
        CHECK(rig.where("menu.0").y < before - 100.0f);
        rig.click("menu");                              // the arrow itself is no item
    }
}

TEST_CASE("The menu goes when the control it belongs to goes", "[overlay][menu]") {
    MenuRig rig;
    rig.open();
    SECTION("deleted") {
        rig.remove(rig.button);
        rig.settle();
    }
    SECTION("hidden") {
        rig.button.setVisible(false);
        rig.ui.requestFrame();
        rig.settle();
    }
    CHECK_FALSE(rig.isOpen());
    CHECK(rig.find("menu") == nullptr);
    CHECK(rig.ui.focused == &rig.panel);
}

TEST_CASE("An action may delete the control and open the next menu", "[overlay][menu]") {
    MenuRig rig;
    auto items = rig.usual();
    items[0].action = [&] {
        rig.remove(rig.button);
        rig.overlay().showContextMenu(rig.usual(), rig.panel, 300, 200);
    };
    rig.overlay().showMenu(std::move(items), rig.button, rig.button.area());
    rig.click("menu.0");
    rig.settle();
    CHECK(rig.isOpen());
    rig.click("menu.1");
    CHECK(rig.chosen == std::vector<std::string>{"copy"});
}

namespace {

class Title final : public Probe, public MenuBarTitle {
public:
    Title(UiContext& context, std::string name, std::function<void(View&)> open) : Probe(context, std::move(name)), open_(std::move(open)) {}
    void openMenu() override { open_(*this); }
    void mouseDown(const juce::MouseEvent& e) override {
        Probe::mouseDown(e);
        openMenu();
    }

private:
    std::function<void(View&)> open_;
};

}  // namespace

TEST_CASE("Along a menu bar the menus follow the pointer and the arrow keys", "[overlay][menu]") {
    Rig rig;
    std::vector<std::string> chosen;
    const auto opens = [&](const std::string& name) {
        return [&rig, &chosen, name](View& title) { rig.overlay().showMenu({item(name + " 1", [&chosen, name] { chosen.push_back(name); }), item(name + " 2")}, title, title.area()); };
    };
    rig.add<Title>(0, 0, 60, 24, "file", opens("file"));
    rig.add<Title>(60, 0, 60, 24, "edit", opens("edit"));
    rig.add<Title>(120, 0, 60, 24, "view", opens("view"));
    rig.settle();

    rig.click("file");
    rig.settle();
    CHECK(rig.overlay().isOpenFor(*rig.find("file")));
    rig.hover("view");
    CHECK(rig.overlay().isOpenFor(*rig.find("view")));
    CHECK_FALSE(rig.overlay().isOpenFor(*rig.find("file")));
    rig.settle();
    CHECK(rig.where("menu.0").x >= 120.0f);

    rig.key("right");                       // around the end
    CHECK(rig.overlay().isOpenFor(*rig.find("file")));
    rig.key("left");
    rig.key("left");
    CHECK(rig.overlay().isOpenFor(*rig.find("edit")));
    rig.key("down");
    rig.key("enter");
    CHECK(chosen == std::vector<std::string>{"edit"});
}

TEST_CASE("Nothing asks for frames while a menu is just open", "[overlay][menu]") {
    MenuRig rig;
    rig.open();
    rig.hover("menu.1");
    rig.settle();
    CHECK_FALSE(rig.ui.frameRequested);
    CHECK_FALSE(rig.frame());
}

TEST_CASE("With reduced motion menus are simply there and gone", "[overlay][menu]") {
    MenuRig rig;
    rig.ui.reducedMotion = true;
    rig.overlay().showMenu(rig.usual(), rig.button, rig.button.area());
    rig.frame();
    const auto one = rig.picture();
    rig.settle();
    CHECK(one.pixels == rig.picture().pixels);
    rig.key("esc");
    rig.frame();
    CHECK(rig.find("menu") == nullptr);
}
