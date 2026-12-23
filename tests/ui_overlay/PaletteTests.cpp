// The command palette: what it offers, what typing finds, what it asks, and how it runs things.
#include "Rig.h"

#include "ui/controls/TextField.h"
#include "ui/overlay/CommandPalette.h"
#include "ui/overlay/PaletteItems.h"

#include <algorithm>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

struct PaletteRig : Rig {
    PaletteRig() : panel(add<Probe>(0, 0, 900, 560, "panel")) {
        ui.focused = &panel;
        command("edit_undo", "Undo", "撤销");
        command("track_add", "Add track", "添加轨道", {optional("name", schema::text("Name")), optional("type", schema::oneOf({"instrument", "audio", "group"}, "What it is")), optional("sound", schema::text("e.g. \"Chip Synth\""))});
        command("track_mute", "Mute track", "静音轨道");
        command("tempo_set", "Set tempo", "设置速度", {required("bpm", schema::number("Beats per minute", 20, 400))}, false);
        command("key_set", "Set key", "设置调性", {required("key", schema::text("e.g. \"A minor\""))}, false);
        command("clip_color", "Colour clip", "片段颜色", {required("color", schema::integer("Colour", 0, 15)), optional("all", schema::boolean("All of them"))});
        command("hidden_thing", "Hidden thing", "隐藏", {}, false);
        settle();
    }
    void open(const std::string& text = {}) {
        openCommandPalette(ui, text);
        settle();
    }
    bool isOpen() const { return overlay().top() != nullptr && overlay().top()->id == "palette_layer"; }
    TextField& field() const { return dynamic_cast<TextField&>(*find("palette")); }
    void write(const std::string& text) {
        input->type(text);
        frame();
    }
    int rows() const {
        int n = 0;
        while (find("palette." + std::to_string(n)) != nullptr) ++n;
        return n;
    }
    std::vector<std::string> titles(const std::string& typed, std::vector<std::string> recent = {}) {
        PaletteSearch search(paletteItems(ui), std::move(recent), ui.chinese);
        std::vector<std::string> out;
        for (const auto& hit : search.find(typed)) out.push_back(search.items()[hit.item].title.in(ui));
        return out;
    }
    bool offers(const std::string& typed, const std::string& title) {
        const auto all = titles(typed);
        return std::find(all.begin(), all.end(), title) != all.end();
    }
    Probe& panel;
};

using Run = std::pair<std::string, Json>;

}  // namespace

// ------------------------------------------------------------------------------------ what there is
TEST_CASE("The palette offers commands, tracks, devices, presets and settings", "[overlay][palette]") {
    PaletteRig rig;
    rig.ui.edit("Test", "", [](Project& p) {
        Track track;
        track.id = TrackId{77};
        track.name = "Bubbly bass";
        p.tracks.emplace_back(std::move(track));
    });
    CHECK(rig.offers("undo", "Undo"));
    CHECK(rig.offers("tempo", "Set tempo"));                    // asks, although it cannot run on its own
    CHECK_FALSE(rig.offers("hidden", "Hidden thing"));
    CHECK(rig.offers("bubbly", "Bubbly bass"));
    CHECK(rig.offers("matcha", "Theme: Matcha"));
    CHECK(rig.offers("tooltips", "Tooltips"));
    CHECK(rig.titles("delete").empty());                        // no such command here, and no shortcut that nobody can carry out
    const auto& device = builtinDevices();
    REQUIRE_FALSE(device.empty());
    for (const auto& spec : device)
        if (spec.kind == DeviceKind::instrument) {
            CHECK(rig.offers(spec.name, spec.name));
            if (!spec.presets.empty()) CHECK(rig.offers(spec.presets.front().name, spec.presets.front().name));
            break;
        }
    std::vector<std::string> ids;
    for (const auto& i : paletteItems(rig.ui))
        if (!i.id.empty()) ids.push_back(i.id);
    std::sort(ids.begin(), ids.end());
    CHECK(std::adjacent_find(ids.begin(), ids.end()) == ids.end());
}

TEST_CASE("Searching: best first, in both languages, recent things ahead", "[overlay][palette]") {
    PaletteRig rig;
    CHECK(rig.titles("set tempo").front() == "Set tempo");      // and not "Set key" with the answer "tempo"
    CHECK(rig.titles("set tempo 128").front() == "Set tempo");
    CHECK(rig.titles("mute").front() == "Mute track");
    CHECK(rig.titles("mute tr").front() == "Mute track");
    CHECK(rig.titles("撤销").front() == "Undo");                // typed in the other language
    CHECK(rig.titles("bpm").front() == "Set tempo");            // by another word for it
    CHECK(rig.titles("qqqq").empty());
    rig.ui.chinese = true;
    CHECK(rig.titles("jygd").front() == "静音轨道");
    CHECK(rig.titles("undo").front() == "撤销");

    // With nothing typed: what was used last, then the rest, everything once.
    const auto all = rig.titles("", {"command:track_mute", "command:gone", "command:edit_undo"});
    REQUIRE(all.size() > 3);
    CHECK(all[0] == "静音轨道");
    CHECK(all[1] == "撤销");
    CHECK(std::count(all.begin(), all.end(), "撤销") == 1);
}

// --------------------------------------------------------------------------------------- using it
TEST_CASE("Open, type, Return: the command runs after the palette has gone", "[overlay][palette]") {
    PaletteRig rig;
    rig.open();
    CHECK(rig.isOpen());
    CHECK(rig.ui.focused == &rig.field());
    CHECK(rig.rows() > 3);
    rig.write("mute");
    CHECK(rig.field().text() == "mute");
    CHECK(rig.rows() >= 1);
    rig.key("enter");
    CHECK_FALSE(rig.isOpen());
    REQUIRE(rig.commandsRun.size() == 1);
    CHECK(rig.commandsRun[0] == Run("track_mute", Json::object()));
    CHECK(rig.ui.focused == &rig.panel);
    rig.settle();
    CHECK(rig.find("palette") == nullptr);
    CHECK(rig.session.settings().get<std::vector<std::string>>("palette.recent", {}) == std::vector<std::string>{"command:track_mute"});

    rig.open();                                                 // and is the first one now
    rig.key("enter");
    CHECK(rig.commandsRun.size() == 2);
    CHECK(rig.commandsRun[1].first == "track_mute");
}

TEST_CASE("The palette closes with Esc, with its own shortcut and with a click beside it", "[overlay][palette]") {
    PaletteRig rig;
    rig.open();
    rig.key("esc");
    CHECK_FALSE(rig.isOpen());
    rig.open();
    rig.key("ctrl+k");
    CHECK_FALSE(rig.isOpen());
    rig.open();
    openCommandPalette(rig.ui);
    CHECK_FALSE(rig.isOpen());
    rig.open();
    rig.input->click(10, 550);
    CHECK_FALSE(rig.isOpen());
    CHECK(rig.panel.log.empty());
    CHECK(rig.commandsRun.empty());
    rig.settle();

    rig.overlay().showDialog("Sure?", "", {});
    openCommandPalette(rig.ui);                                 // a dialog wants its answer first
    CHECK_FALSE(rig.isOpen());
}

TEST_CASE("Arrows, wheel and mouse choose in the palette", "[overlay][palette]") {
    PaletteRig rig;
    rig.open("track");
    REQUIRE(rig.rows() >= 2);
    const auto expected = [&](std::size_t n) {
        PaletteSearch search(paletteItems(rig.ui), {}, false);
        const auto hits = search.find("track");
        return search.items()[hits.at(n).item].id;
    };
    rig.key("down");
    rig.key("up");
    rig.key("down");
    const std::string second = expected(1);
    rig.key("enter");
    REQUIRE(rig.commandsRun.size() == 1);
    CHECK("command:" + rig.commandsRun[0].first == second);
    rig.settle();

    rig.session.settings().set("palette.recent", Json::array());
    rig.open("track");
    const std::string first = expected(0);
    rig.click("palette.0");
    REQUIRE(rig.commandsRun.size() == 2);
    CHECK("command:" + rig.commandsRun[1].first == first);
    rig.settle();

    // The list came up below a pointer that did not move: the keyboard decides.
    rig.input->move(450, 200);
    rig.session.settings().set("palette.recent", Json::array());
    rig.open("track");
    rig.input->move(450, 200);
    rig.key("enter");
    REQUIRE(rig.commandsRun.size() == 3);
    CHECK("command:" + rig.commandsRun[2].first == first);
}

TEST_CASE("Nothing found: Return does nothing", "[overlay][palette]") {
    PaletteRig rig;
    rig.open("qqqqq");
    CHECK(rig.rows() == 0);
    rig.key("enter");
    rig.key("down");
    rig.key("tab");
    CHECK(rig.isOpen());
    CHECK(rig.commandsRun.empty());
}

// ------------------------------------------------------------------------------------ with answers
TEST_CASE("What needs an answer asks for it in the same field", "[overlay][palette]") {
    PaletteRig rig;
    rig.open("set tempo");
    rig.key("enter");
    CHECK(rig.isOpen());
    CHECK(rig.commandsRun.empty());
    CHECK(rig.field().isEmpty());
    CHECK(rig.field().placeholder.en.find("Tempo") == 0);
    rig.key("enter");                                           // nothing typed: nothing happens
    CHECK(rig.isOpen());
    rig.write("abc");
    rig.key("enter");                                           // that is no tempo
    CHECK(rig.isOpen());
    CHECK(rig.field().isInvalid());
    CHECK(rig.toasts.size() == 1);
    rig.field().replaceAll("132");
    CHECK_FALSE(rig.field().isInvalid());
    rig.key("enter");
    CHECK_FALSE(rig.isOpen());
    REQUIRE(rig.commandsRun.size() == 1);
    CHECK(rig.commandsRun[0] == Run("tempo_set", {{"bpm", 132}}));
}

TEST_CASE("The answer can be typed right behind the command", "[overlay][palette]") {
    PaletteRig rig;
    rig.open("tempo 128");
    rig.key("enter");
    REQUIRE(rig.commandsRun.size() == 1);
    CHECK(rig.commandsRun[0] == Run("tempo_set", {{"bpm", 128}}));
    rig.settle();
    rig.open("key F# minor");
    rig.key("enter");
    REQUIRE(rig.commandsRun.size() == 2);
    CHECK(rig.commandsRun[1] == Run("key_set", {{"key", "F# minor"}}));
}

TEST_CASE("Tab leads to the things that could be said, and back again", "[overlay][palette]") {
    PaletteRig rig;
    rig.open("add track");
    rig.key("tab");                                             // name
    CHECK(rig.field().placeholder.en.find("Name") == 0);
    rig.write("Lead");
    rig.key("tab");                                             // type: choices
    CHECK(rig.rows() >= 3);
    rig.write("aud");
    rig.key("tab");                                             // sound
    rig.key("shift+tab");
    rig.key("shift+tab");
    CHECK(rig.field().text() == "Lead");                        // what was said is still there
    rig.key("tab");
    rig.key("tab");
    rig.key("enter");                                           // enough
    REQUIRE(rig.commandsRun.size() == 1);
    CHECK(rig.commandsRun[0] == Run("track_add", {{"name", "Lead"}, {"type", "audio"}}));
    rig.settle();

    rig.open("add track");
    rig.key("tab");
    rig.key("esc");                                             // back to the search first
    CHECK(rig.isOpen());
    CHECK(rig.field().text() == "add track");
    rig.key("tab");
    rig.key("backspace");                                       // the same from an empty field
    CHECK(rig.field().text() == "add track");
    rig.key("esc");
    CHECK_FALSE(rig.isOpen());
}

TEST_CASE("Choices, colours and optional things", "[overlay][palette]") {
    PaletteRig rig;
    rig.open("colour clip");
    rig.key("enter");
    CHECK(rig.rows() == 16);
    rig.write("teal");
    CHECK(rig.rows() == 1);
    rig.key("enter");                                           // what is not required is not asked
    REQUIRE(rig.commandsRun.size() == 1);
    CHECK(rig.commandsRun[0] == Run("clip_color", {{"color", 5}}));

    const auto items = paletteItems(rig.ui);
    const auto it = std::find_if(items.begin(), items.end(), [](const PaletteItem& i) { return i.id == "command:track_add"; });
    REQUIRE(it != items.end());
    const auto questions = questionsFor(rig.ui, *it);
    REQUIRE(questions.size() == 3);
    CHECK(questions[1].choices.size() == 3);
    CHECK(questions[1].choices[1].title.en == "Audio");
    CHECK(questions[2].hint.zh == "例如 Chip Synth");
}

// ------------------------------------------------------------------------------------------ guests
TEST_CASE("Panels offer their own things, for as long as they live", "[overlay][palette]") {
    PaletteRig rig;
    int shown = 0;
    std::string sentence;
    {
        const Connection connection = offerInPalette(rig.ui, [&](PaletteOffer& offer) {
            PaletteItem i;
            i.title = {"Show samples", "显示采样"};
            i.run = [&](const Json&) { ++shown; return true; };
            offer.items.push_back(std::move(i));
            offer.askAi = [&](const std::string& s) { sentence = s; };
        });
        rig.open("show samples");
        rig.key("enter");
        CHECK(shown == 1);
        rig.settle();
        CHECK(rig.session.settings().get<std::vector<std::string>>("palette.recent", {}).empty());     // it has no id to remember

        rig.open("make the chorus brighter");                   // no command says that
        CHECK(rig.rows() == 1);
        rig.key("enter");
        CHECK(sentence == "make the chorus brighter");
        rig.settle();
    }
    rig.open("show samples");
    CHECK(std::string(rig.titles("show samples").empty() ? "" : rig.titles("show samples").front()) != "Show samples");
}

TEST_CASE("What the palette runs may open the next thing, or the palette itself", "[overlay][palette]") {
    PaletteRig rig;
    const Connection connection = offerInPalette(rig.ui, [&](PaletteOffer& offer) {
        PaletteItem i;
        i.title = "Ask something";
        i.run = [&](const Json&) { rig.overlay().showDialog("Sure?", "", {}); return true; };
        offer.items.push_back(i);
        i.title = "Again please";
        i.run = [&](const Json&) { openCommandPalette(rig.ui, "undo"); return true; };
        offer.items.push_back(i);
    });
    rig.open("ask something");
    rig.key("enter");
    CHECK(rig.overlay().isModal());
    rig.key("esc");
    rig.settle();
    rig.open("again please");
    rig.key("enter");
    CHECK(rig.isOpen());
    CHECK(rig.field().text() == "undo");
    rig.settle();
}

TEST_CASE("Settings in the palette take effect and are remembered", "[overlay][palette]") {
    PaletteRig rig;
    rig.open("theme night");
    rig.key("enter");
    CHECK(rig.ui.theme->id == "night");
    CHECK(rig.session.settings().get("ui.theme", std::string()) == "night");
    rig.settle();
    rig.open("chinese");
    rig.key("enter");
    CHECK(rig.ui.chinese);
    CHECK(rig.session.settings().get("ui.language", std::string()) == "zh");
}

TEST_CASE("The palette fits into a small window and rests when nothing happens", "[overlay][palette]") {
    PaletteRig rig;
    for (char c = 'a'; c <= 'z'; ++c) rig.command(std::string("extra_") + c, std::string("Extra ") + c, "");
    rig.root.setSize(420, 320);
    rig.layer->resize();
    rig.open();
    const RectF list = rig.where("palette.list");
    CHECK(list.bottom() <= 320);
    CHECK(list.x >= 0);
    CHECK(list.right() <= 420);
    rig.root.setSize(900, 600);
    rig.layer->resize();
    rig.settle();
    CHECK(rig.where("palette.list").w == 600);
    const int last = rig.rows() - 1;
    REQUIRE(last > 20);
    for (int i = 0; i < last; ++i) rig.key("down");             // the choice stays in view
    rig.settle();
    const std::string id = "palette." + std::to_string(last);
    CHECK(rig.where(id).y >= rig.where("palette.list").y);
    CHECK(rig.where(id).bottom() <= rig.where("palette.list").bottom());
    CHECK(rig.where("palette.0").bottom() < rig.where("palette.list").y);
    rig.key("down");                                            // around the end
    rig.settle();
    CHECK(rig.where("palette.0").y >= rig.where("palette.list").y);
}
