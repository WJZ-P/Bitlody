// The pages of the settings: what they show is true, what they change is stored and works at once.
#include "Rig.h"

#include "api/ApiServer.h"
#include "ui/overlay/Shortcuts.h"
#include "ui/settings/Pages.h"

using namespace bitlody;
using namespace bitlody::ui;
using namespace bitlody::ui::test;
using Catch::Approx;

TEST_CASE("every page opens, in both languages and in small windows") {
    for (const auto& [w, h] : {std::pair{1280, 800}, {960, 600}, {683, 384}, {500, 320}}) {
        Rig rig(w, h);
        rig.openSettings("");
        gfx::DrawList list;
        FrameMaker maker(rig.ui(), *rig.root);
        double now = 1.0;
        for (const auto& page : settingsPages()) {
            INFO(page.id << " in " << w << " x " << h);
            rig.view().showPage(page.id);
            CHECK(rig.view().page() == page.id);
            for (const bool chinese : {true, false}) {
                rig.context->chinese = chinese;
                rig.frames(20);
                CHECK(maker.make(now += 0.1, w, h, 1.0f, list, true));
            }
            // Nothing sticks out of its page.
            View& v = rig.get<View>("settings." + page.id);
            const auto& form = *dynamic_cast<ScrollView&>(v).content();
            for (auto* child : form.getChildren())
                if (child->isVisible()) CHECK(child->getRight() <= form.getWidth());
        }
        CHECK(rig.settings().get<std::string>("settings.page", {}) == "about");
        rig.key("esc");
        rig.frames();
        rig.messages();
        rig.openSettings("");
        CHECK(rig.view().page() == "about");        // where it was
        CHECK(rig.computer.listeners == 0);
    }
}

TEST_CASE("the page about Bitlody leads to its source code") {
    Rig rig;
    rig.openSettings("about");
    rig.click("settings.about.source");
    CHECK(rig.computer.pages == std::vector<std::string>{"https://github.com/WJZ-P/Bitlody"});
}

TEST_CASE("the sound card") {
    Rig rig;
    rig.openSettings("audio");
    CHECK(rig.computer.listeners == 1);
    CHECK(rig.get<Dropdown>("settings.audio.output").index() == 0);
    CHECK(rig.get<Dropdown>("settings.audio.buffer").index() == 2);
    rig.click("settings.audio.test");
    CHECK(rig.computer.tests == 1);

    rig.choose("settings.audio.output", 1);
    REQUIRE(rig.computer.asked.size() == 1);
    CHECK(rig.computer.asked[0] == Json{{"output", "Headphones (Realtek Audio)"}});
    rig.computer.asked.clear();
    rig.choose("settings.audio.input", 1);
    CHECK(rig.computer.asked[0] == Json{{"input", "Microphone Array (Realtek Audio)"}});
    rig.computer.asked.clear();
    rig.choose("settings.audio.input", 0);
    CHECK(rig.computer.asked[0] == Json{{"input", "none"}});
    rig.computer.asked.clear();
    rig.choose("settings.audio.rate", 3);
    CHECK(rig.computer.asked[0]["sample_rate"] == Approx(96000.0));
    rig.computer.asked.clear();

    SECTION("a driver that does not start") {
        rig.computer.failsWith = "Couldn't create the ASIO buffers";
        rig.choose("settings.audio.system", 2);
        CHECK_FALSE(rig.shows("settings.audio.test"));
        CHECK(rig.shows("settings.audio.retry"));
        rig.computer.failsWith.clear();
        rig.computer.asked.clear();
        rig.click("settings.audio.retry");
        CHECK(rig.waitUntil([&] { return !rig.computer.asked.empty(); }));
        rig.messages(80);
        rig.frames(2);
        CHECK(rig.shows("settings.audio.test"));
    }
    SECTION("the counter of dropouts starts again") {
        rig.computer.audio.dropouts = 7;
        rig.messages(400);
        rig.click("settings.audio.reset_dropouts");
    }
    SECTION("another page: nobody measures any more") {
        rig.view().showPage("midi");
        CHECK(rig.computer.listeners == 0);
        rig.view().showPage("audio");
        CHECK(rig.computer.listeners == 1);
        rig.key("esc");
        rig.frames();
        rig.messages();
        CHECK(rig.computer.listeners == 0);
    }
    SECTION("closed while a device is being opened") {
        auto& d = rig.get<Dropdown>("settings.audio.output");
        d.onChange(0);
        rig.key("esc");
        rig.frames();
        rig.messages(120);
        CHECK(rig.computer.asked.empty());
    }
}

TEST_CASE("MIDI") {
    Rig rig;
    rig.openSettings("midi");
    CHECK(rig.get<Switch>("settings.midi.input1").isOn());
    CHECK_FALSE(rig.get<Switch>("settings.midi.input3").isOn());
    CHECK_FALSE(rig.shows("settings.midi.input4"));

    rig.clickAt("settings.midi.takeover", 0.75f);
    CHECK(rig.settings().get<std::string>("midi.takeover", {}) == "jump");
    rig.click("settings.midi.typing");
    CHECK(rig.session->editor().typingKeyboard);

    // The keys on the page play, and let go when the dialog closes with one of them held.
    rig.show("settings.midi.keys");
    const RectF keys = rig.get<View>("settings.midi.keys").areaIn(*rig.root);
    rig.input->press(keys.cx(), keys.bottom() - 6.0f);
    int down = -1;
    for (int p = 0; p < 128; ++p)
        if (rig.session->engine().midi().isKeyDown(p)) down = p;
    CHECK(down >= 0);
    rig.key("esc");
    rig.frames();
    rig.messages();
    CHECK_FALSE(rig.session->engine().midi().isKeyDown(std::max(0, down)));

    rig.computer.inputs.clear();
    rig.openSettings("midi");
    CHECK_FALSE(rig.shows("settings.midi.input1"));
}

TEST_CASE("appearance changes at once and is remembered") {
    Rig rig;
    rig.openSettings("appearance");
    for (const auto& theme : {"night", "milk", "matcha", "slate"}) {
        rig.click(std::string("theme.") + theme);
        CHECK(rig.context->theme->id == theme);
        CHECK(rig.settings().get<std::string>("ui.theme", {}) == theme);
    }
    rig.clickAt("settings.language", 0.25f);
    const bool first = rig.context->chinese;
    rig.clickAt("settings.language", 0.75f);
    CHECK(rig.context->chinese != first);
    CHECK(rig.settings().get<std::string>("ui.language", {}) == (rig.context->chinese ? "zh" : "en"));
    rig.click("settings.zoom.in");
    const float zoom = rig.settings().get("ui.zoom", 1.0f);
    CHECK(zoom > 1.0f);
    rig.click("settings.zoom.out");
    CHECK(rig.settings().get("ui.zoom", 1.0f) < zoom);
}

TEST_CASE("the AI page") {
    Rig rig;
    rig.openSettings("ai");
    CHECK_FALSE(rig.get<Switch>("settings.ai.server").isOn());
    CHECK_FALSE(rig.shows("settings.ai.token"));

    // On a port of its own: the user may have a Bitlody running right now.
    rig.settings().set("server.port", 18737);
    rig.click("settings.ai.server");
    REQUIRE(rig.session->server() != nullptr);
    CHECK(rig.settings().get("server.enabled", false));
    CHECK(rig.waitUntil([&] { return rig.session->server()->isRunning() || !rig.session->server()->error().empty(); }));
    CHECK(rig.shows("settings.ai.token"));
    rig.click("settings.ai.copy_token");
    CHECK(rig.copied == rig.session->server()->token());
    CHECK_FALSE(rig.copied.empty());

    rig.click("settings.ai.server");
    CHECK(rig.session->server() == nullptr);
    CHECK_FALSE(rig.settings().get("server.enabled", true));
    rig.click("settings.ai.server");
    REQUIRE(rig.session->server() != nullptr);

    for (const auto& [share, value] : {std::pair{0.5f, "propose"}, {0.85f, "read"}, {0.15f, "full"}}) {
        rig.clickAt("settings.ai.access", share);
        CHECK(rig.settings().get<std::string>("ai.access", {}) == value);
    }

    // All six programs, each with a line to copy.
    for (const char* client : {"claude", "claude-desktop", "codex", "gemini", "cursor", "vscode"}) {
        INFO(client);
        rig.show(std::string("settings.ai.command.") + client);
        const RectF box = rig.get<View>(std::string("settings.ai.command.") + client).areaIn(*rig.root);
        rig.copied.clear();
        rig.input->click(box.right() - 40.0f, box.y + 18.0f);
        CHECK(rig.copied.find("bitlody") != std::string::npos);
    }
    rig.click("settings.ai.connect.codex");
    REQUIRE(rig.computer.connects.size() == 1);
    CHECK(rig.computer.connects[0].client == "codex");
    CHECK_FALSE(rig.get<Button>("settings.ai.connect.codex").isEnabled());
    rig.computer.connects[0].done(true, "done");
    CHECK(rig.get<Button>("settings.ai.connect.codex").isEnabled());
    // The dialog may be gone when the answer comes.
    rig.click("settings.ai.connect.cursor");
    REQUIRE(rig.computer.connects.size() == 2);

    rig.click("settings.ai.server");
    CHECK(rig.session->server() == nullptr);
    CHECK_FALSE(rig.settings().get("server.enabled", true));
    rig.key("esc");
    rig.frames();
    rig.messages();
    rig.computer.connects[1].done(false, "no");
}

TEST_CASE("keys can be changed") {
    Rig rig;
    rig.openSettings("shortcuts");
    auto& keys = shortcuts(rig.ui());
    auto& search = rig.get<TextField>("settings.shortcuts.search");
    auto& list = rig.get<ListView>("settings.shortcuts.list");
    const auto open = [&](const std::string& words) {
        search.setText(words);
        search.onChange(words);
        rig.frames(2);
        const RectF at = list.areaIn(*rig.root);
        const RectF row = list.rowArea(1);          // 0 is the title of its group
        rig.input->click(at.x + 60.0f, at.y + row.cy());
        rig.frames();
        REQUIRE(rig.find("settings.shortcuts.catcher") != nullptr);
    };
    open(keys.byId("view.mixer")->title);
    rig.key("ctrl+alt+shift+k");
    CHECK(keys.byId("view.mixer")->keys.front() == *KeyCombo::parse("ctrl+alt+shift+k"));
    CHECK(keys.byId("view.mixer")->keys.size() == keys.byId("view.mixer")->defaults.size() + 1);     // the old ones still work

    SECTION("a key that is taken is only taken over on demand") {
        const auto taken = *KeyCombo::parse("ctrl+s");
        rig.key("ctrl+s");
        CHECK(keys.byId("song.save")->keys.front() == taken);
        rig.click("settings.shortcuts.take");
        CHECK(keys.byId("song.save")->keys.empty());
        CHECK(keys.byId("view.mixer")->keys.front() == taken);
        rig.click("settings.shortcuts.reset_one");
        CHECK(keys.byId("view.mixer")->keys == keys.byId("view.mixer")->defaults);
        rig.click("settings.shortcuts.done");
        rig.frames();
        rig.messages();
        CHECK(rig.find("settings.shortcuts.catcher") == nullptr);
        rig.click("settings.shortcuts.reset");
        rig.frames();
        rig.click("dialog.1");
        rig.frames();
        CHECK(keys.byId("song.save")->keys == keys.byId("song.save")->defaults);
        CHECK(rig.find("settings.shortcuts") != nullptr);   // only the question has closed
    }
    SECTION("Esc closes the catcher and nothing else") {
        rig.key("esc");
        rig.frames();
        rig.messages();
        CHECK(rig.find("settings.shortcuts.catcher") == nullptr);
        CHECK(rig.find("settings.shortcuts") != nullptr);
    }
    SECTION("the arrow in the row brings the standard key back") {
        rig.key("esc");
        rig.frames();
        const RectF at = list.areaIn(*rig.root);
        rig.input->click(at.right() - 14.0f, at.y + list.rowArea(1).cy());
        rig.frames(2);
        CHECK(keys.byId("view.mixer")->keys == keys.byId("view.mixer")->defaults);
    }
    // Searching for a key finds what it does.
    search.setText("Ctrl+D");
    search.onChange("Ctrl+D");
    rig.frames(2);
    CHECK(list.rowCount() >= 2);
    search.onChange("no such thing");
    rig.frames(2);
}

TEST_CASE("the welcome page") {
    Rig rig;
    rig.openWelcome();
    REQUIRE(rig.find("welcome") != nullptr);
    rig.click("theme.night");
    CHECK(rig.context->theme->id == "night");
    rig.click("welcome.test");
    CHECK(rig.computer.tests == 1);
    rig.click("welcome.connect");
    REQUIRE(rig.computer.connects.size() == 1);
    CHECK(rig.computer.connects[0].client == "claude");
    rig.computer.connects[0].done(true, {});

    // The three tips can be tried.
    rig.show("welcome.knob");
    const RectF knob = rig.get<View>("welcome.knob").areaIn(*rig.root);
    rig.input->press(knob.cx(), knob.cy());
    rig.input->drag(knob.cx(), knob.cy() - 30.0f);
    rig.input->release(knob.cx(), knob.cy() - 30.0f);
    rig.input->click(knob.cx(), knob.cy(), {}, 2);
    rig.frames(4);
    rig.show("welcome.steps");
    const RectF steps = rig.get<View>("welcome.steps").areaIn(*rig.root);
    rig.input->press(steps.x + 4.0f, steps.cy());
    rig.input->drag(steps.right() - 4.0f, steps.cy());
    rig.input->release(steps.right() - 4.0f, steps.cy());
    rig.input->press(steps.x + 4.0f, steps.cy(), juce::ModifierKeys(juce::ModifierKeys::rightButtonModifier));
    rig.input->release(steps.x + 4.0f, steps.cy());
    rig.frames(4);

    // Starting with an empty song asks when there is something to lose.
    REQUIRE(rig.session->run("track_add", {{"name", "Mine"}}));
    rig.click("welcome.start1");
    rig.frames();
    CHECK(rig.session->document().project().tracks.size() == 1);
    REQUIRE(rig.find("dialog.1") != nullptr);
    rig.key("esc");
    rig.frames();
    rig.messages();
    CHECK(rig.find("welcome") != nullptr);
    rig.click("welcome.start1");
    rig.frames();
    rig.click("dialog.1");                          // of the question, which is on top
    rig.frames();
    rig.messages();
    CHECK_FALSE(rig.session->document().isModified());
    CHECK(rig.session->document().historyPosition() == 0);
    REQUIRE(rig.session->document().project().tracks.size() == 1);
    CHECK(rig.session->document().project().tracks[0]->name != "Mine");
    CHECK(rig.session->document().project().tracks[0]->clips.size() == 1);
    CHECK(rig.find("welcome") == nullptr);
}
