// Pictures for people: what shot_ai cannot show, because it needs an AI that does something. Not part of the normal run:
//
//     BITLODY_SHEETS=/tmp/sheets test_ui_ai "[.picture]"
//
// BITLODY_SHEET_THEME, _LANGUAGE ("en"), _SCALE and _SCENE (the beginning of a name) choose what is drawn.
#include "Rig.h"
#include "api/ApiServer.h"

#include <cstdlib>
#include <functional>
#include <string>

using namespace bitlody;
using namespace bitlody::testing;
using assistant::Mode;

namespace {

std::string option(const char* name, const char* fallback) {
    const char* const v = std::getenv(name);
    return v != nullptr ? v : fallback;
}

// One scene in a fresh panel with the test song; `play` brings it about, then a picture is taken.
void scene(const std::string& name, std::shared_ptr<Script> script, const std::function<void(Rig&)>& play, int width = 316, int height = 900, assistant::AssistantOptions options = {}) {
    const std::string folder = option("BITLODY_SHEETS", ""), wanted = option("BITLODY_SHEET_SCENE", "");
    if (folder.empty() || name.rfind(wanted, 0) != 0) return;
    Rig r(std::move(script), width, height, std::move(options));
    REQUIRE(r.session->openSong(juce::File(BITLODY_SOURCE_DIR).getChildFile("tests/data/ui_song.bitlody")));
    r.ui.theme = &findTheme(option("BITLODY_SHEET_THEME", "slate"));
    r.ui.chinese = option("BITLODY_SHEET_LANGUAGE", "zh") != "en";
    r.run(0.3);
    play(r);
    r.picture(folder + "/" + name + ".png", static_cast<float>(std::atof(option("BITLODY_SHEET_SCALE", "2").c_str())));
}

const char* words(const char* en, const char* zh) { return option("BITLODY_SHEET_LANGUAGE", "zh") == "en" ? en : zh; }

void selectClip(Rig& r, const char* id) {
    auto& e = r.ui.editor();
    e.clip = *ClipId::parse(id);
    e.clips = {e.clip};
    e.track = {};
    for (const auto& t : r.song().tracks)
        for (const auto& c : t->clips)
            if (c->id == e.clip) e.track = t->id;
    e.notify();
    r.run(0.1);
}

void ask(Rig& r, const std::string& text) {
    r.click("ai.input");
    r.send(text);
}

Json notes(int bar, int count) {
    Json list = Json::array();
    for (int i = 0; i < count; ++i) list.push_back({{"p", 57 + 2 * i}, {"at", std::to_string(bar) + ":" + std::to_string(3 + i / 4) + "." + std::to_string(1 + i % 4)}, {"len", 0.25}, {"v", 90 + i * 2}});
    return list;
}

// The conversation of the concept picture.
std::shared_ptr<Script> conversation() {
    const auto s = std::make_shared<Script>();
    s->call("notes_read", {{"clip", "c28"}});
    s->call("notes_write", {{"clip", "c28"}, {"notes", notes(12, 8)}}).usage = {2100, 21400, 0, 420};
    s->say(words("There you go: 8 notes in the second half of bar 12, climbing up **A minor** right into the first beat of the chorus.", "好喵～第 12 小节后半补了 8 个音，沿 **A 小调**往上爬，正好落进副歌第一拍。")).usage = {900, 23400, 0, 180};
    s->call("track_edit", {{"ops", Json::array({Json({{"op", "add"}, {"name", words("String pad", "弦乐铺底 2")}, {"color", 11}, {"volume", "-14dB"}})})}});
    s->call("device_edit", {{"ops", Json::array({Json({{"op", "set"}, {"device", "d50"}, {"params", {{"b5_freq", 2800}, {"b5_gain", -3.5}}}})})}});
    s->say(words("Done, an octave lower at -14 dB. I left some room for the voice at 2.8 kHz.", "写好啦，低八度铺在 -14 dB，2.8 kHz 让出了一点位置。"));
    return s;
}

void playConversation(Rig& r) {
    selectClip(r, "c28");
    ask(r, words("A rising fill at the end of the verse, into the chorus", "主歌结尾加一段上行填充，带进副歌"));
    r.settle();
    ask(r, words("Strings below it, but keep out of the way of the voice", "弦乐铺底也来一轨，别盖过人声"));
    r.settle();
}

}  // namespace

TEST_CASE("the panel in all its states", "[.picture]") {
    scene("01-empty", std::make_shared<Script>(), [](Rig& r) { r.ui.editor().clip = {}; r.ui.editor().track = {}; r.ui.editor().notify(); r.run(0.5); });
    scene("02-selected", std::make_shared<Script>(), [](Rig& r) { selectClip(r, "c28"); r.run(0.4); });
    scene("03-conversation", conversation(), playConversation);

    {
        const auto s = conversation();
        s->say(words("Let me listen to the chorus. The low end is a bit ", "我先听一下副歌。低频这里有点")).hangs = true;
        scene("04-writing", s, [](Rig& r) {
            playConversation(r);
            ask(r, words("How does the chorus sound?", "副歌听起来怎么样？"));
            r.until([&] { return r.assistant().phase() == assistant::Phase::writing; });
            r.run(0.5);
        });
    }
    {
        const auto s = std::make_shared<Script>();
        auto& a = s->say("");
        a.thought = words("The user wants more energy in the chorus. The kick and the bass share the same register, so I should look at the levels first and then at the pattern of the bass.", "用户希望副歌更有力量。底鼓和贝斯在同一个音区，我应该先看看电平，再看贝斯的节奏型。");
        a.text.clear();
        a.hangs = true;
        scene("05-thinking", s, [](Rig& r) {
            ask(r, words("More energy in the chorus", "副歌更有力量一点"));
            r.run(0.6);
            r.type(words("and a longer ending", "结尾也长一点"));
            r.key("enter");
            r.run(0.5);
        });
    }
    {
        const auto s = std::make_shared<Script>();
        s->call("track_edit", {{"ops", Json::array({Json({{"op", "remove"}, {"track", "t42"}})})}});
        s->say("ok");
        scene("06-question", s, [](Rig& r) {
            ask(r, words("Remove the strings", "把弦乐删掉"));
            r.until([&] { return r.assistant().question() != nullptr; });
            r.run(0.8);
        });
    }
    const auto proposal = [] {
        const auto s = std::make_shared<Script>();
        s->call("notes_write", {{"clip", "c28"}, {"notes", notes(12, 8)}});
        s->call("track_edit", {{"ops", Json::array({Json({{"op", "set"}, {"track", "t17"}, {"volume", "-9dB"}}), Json({{"op", "add"}, {"name", words("String pad", "弦乐铺底 2")}, {"color", 11}})})}});
        s->say(words("I put a rising fill into bar 12 and turned the bass down a little. Listen to both versions and take what you like.", "第 12 小节加了上行填充，贝斯稍微收了一点。两个版本都听听，喜欢哪部分就收下哪部分。"));
        return s;
    };
    const auto propose = [](Rig& r) {
        r.assistant().setMode(Mode::propose);
        selectClip(r, "c28");
        ask(r, words("A rising fill at the end of the verse, into the chorus", "主歌结尾加一段上行填充，带进副歌"));
        r.settle();
        r.run(0.6);
    };
    scene("07-proposal", proposal(), propose);
    scene("08-proposal-part", proposal(), [&](Rig& r) {
        propose(r);
        r.get<ProposalCard>("ai.proposal").setPart(0, false);
        r.run(0.2);
        r.click("ai.proposal.play");
        r.run(0.6);
        const RectF card = r.where("ai.proposal");
        r.input->move(card.x + 80.0f, card.y + 95.0f);
        r.run(0.2);
    });
    {
        const auto s = std::make_shared<Script>();
        s->fail("offline");
        s->fail("bad_key");
        s->fail("bad_request", "messages.2.content.1: `tool_use` ids were found without `tool_result` blocks immediately after");
        s->say("...").stop = assistant::ModelReply::Stop::length;
        scene("09-problems", s, [](Rig& r) {
            for (int i = 0; i < 4; ++i) {
                ask(r, words("Hello", "你好"));
                r.settle();
            }
        });
    }
    {
        const auto s = std::make_shared<Script>();
        s->say(words("## What I heard\nThe mix is **well balanced**, but three things stand out:\n\n1. The bass and the kick meet at `60 Hz`, so both lose weight.\n2. The voice is a little dark above 3 kHz.\n3. The chorus is only 0.8 dB louder than the verse.\n\n| Part | LUFS |\n|---|---|\n| Verse | -14.2 |\n| Chorus | -13.4 |\n\n> Loudness is measured over the whole part.\n\n```\nKick  x...x...x...x...\nBass  x..x..x.x..x..x.\n```\nMore about it in the [guide](https://example.com/loudness). Shall I start with the bass?",
                     "## 听完的感觉\n整体**平衡不错**，有三处比较明显：\n\n1. 贝斯和底鼓都挤在 `60 Hz`，两边都不够有力。\n2. 人声 3 kHz 以上有点暗。\n3. 副歌只比主歌响 0.8 dB，推进感不够。\n\n| 段落 | 响度 |\n|---|---|\n| 主歌 | -14.2 |\n| 副歌 | -13.4 |\n\n> 响度按整段计算。\n\n```\n底鼓  x...x...x...x...\n贝斯  x..x..x.x..x..x.\n```\n更多说明见[响度指南](https://example.com/loudness)。要先从贝斯开始吗？"));
        scene("10-markdown", s, [](Rig& r) {
            ask(r, words("Listen to the mix and tell me what would help most", "听一遍混音，告诉我最该改的地方"));
            r.settle();
        });
    }
    scene("11-mentions", std::make_shared<Script>(), [](Rig& r) {
        r.click("ai.input");
        r.type(words("Make @", "把 @"));
        r.key("down");
        r.run(0.3);
    });
    scene("12-model-menu", std::make_shared<Script>(), [](Rig& r) { r.click("ai.model"); r.run(0.4); });
    scene("13-mode-menu", std::make_shared<Script>(), [](Rig& r) { r.click("ai.mode"); r.run(0.4); });
    scene("14-history", conversation(), [](Rig& r) {
        playConversation(r);
        r.click("ai.new");
        ask(r, words("What can you do?", "你能做什么？"));
        r.settle();
        r.click("ai.history");
        r.run(0.4);
    });
    scene("15-steps-open", conversation(), [](Rig& r) {
        playConversation(r);
        r.click("ai.steps");
        r.run(0.6);
        const RectF list = r.where("ai.activity");
        r.input->move(list.right() - 26.0f, list.bottom() - 30.0f);
        r.run(0.3);
    });
    {
        assistant::AssistantOptions o;
        o.findProgram = [](const std::function<bool()>&) {
            assistant::ClaudeProgram p;
            p.path = "/usr/local/bin/claude";
            p.version = "2.1.308";
            return p;
        };
        scene("16-setup", nullptr, [](Rig& r) {
            r.assistant().lookForClaude();
            r.until([&] { return r.assistant().claude().found(); });
            r.get<SetupPage>("ai.setup").opened();
            r.run(0.6);
        }, 316, 900, o);
        scene("17-setup-key", nullptr, [](Rig& r) {
            const RectF card = r.where("ai.setup.service.key");
            r.input->click(card.cx(), card.y + 24.0f);
            r.run(0.6);
        }, 316, 900, o);
    }
    scene("18-narrow", conversation(), playConversation, 240, 620);
    scene("19-wide", conversation(), playConversation, 560, 700);
    scene("20-low", conversation(), playConversation, 316, 360);
    scene("21-tiny", conversation(), playConversation, 170, 200);
    scene("22-huge", conversation(), playConversation, 900, 1300);
    {
        const auto s = std::make_shared<Script>();
        const std::string name = words("Extraordinarily long name of a string ensemble that nobody would ever write", "一个长得不可思议的弦乐合奏轨道名字没有人会真的这样写它但总有人试");
        s->call("track_edit", {{"ops", Json::array({Json({{"op", "add"}, {"name", name}, {"volume", "-14dB"}}), Json({{"op", "set"}, {"track", "t23"}, {"name", name + " 2"}})})}});
        s->say("https://example.com/" + std::string(80, 'a') + "/index.html " + name);
        scene("23-long", s, [name](Rig& r) {
            selectClip(r, "c28");
            ask(r, name + " " + std::string(90, 'x'));
            r.settle();
            r.command("track_edit", {{"ops", Json::array({Json({{"op", "set"}, {"track", "t17"}, {"volume", "-9dB"}})})}}, "An external client with a very long name indeed 1.0");
            r.click("ai.input");
            r.type("one\ntwo\nthree\nfour\nfive\nsix\nseven\neight\nnine");
            r.run(0.5);
        });
    }
    scene("24-clients", conversation(), [](Rig& r) {
        playConversation(r);
        r.command("track_edit", {{"ops", Json::array({Json({{"op", "set"}, {"track", "t17"}, {"mute", true}})})}}, "Claude Code");
        runForAi(*r.session, Actor::ai("Codex"), "notes_read", {{"clip", "c99999"}}, [](CommandResult result) { CHECK_FALSE(result.ok()); });
        r.command("notes_read", {{"clip", "c28"}}, "Claude Code");
        r.rest();
        if (!r.sees("ai.activity.follow")) r.click("ai.steps");
        r.run(0.5);
        r.hover("ai.activity.follow");
        r.run(0.4);
    });
    scene("25-setup-other", nullptr, [](Rig& r) {
        const RectF card = r.where("ai.setup.service.other");
        r.input->click(card.cx(), card.y + 24.0f);
        r.run(0.6);
        r.hover("ai.setup.other.use");
        r.run(0.3);
    });
}
