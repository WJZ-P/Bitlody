// The small sentences of the panel: when, where, what changed, and what went wrong.
#include "Rig.h"
#include "ui/ai/Texts.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <string>

using namespace bitlody;
using namespace bitlody::testing;

TEST_CASE("how long ago something was") {
    Rig r(nullptr);
    const double noon = static_cast<double>(juce::Time(2026, 5, 15, 12, 0).toMilliseconds()) / 1000.0;
    CHECK(agoText(r.ui, noon - 5.0, noon) == "just now");
    CHECK(agoText(r.ui, noon - 60.0 * 12.0, noon) == "12 min ago");
    CHECK(agoText(r.ui, noon - 3600.0 * 3.0, noon) == "09:00");
    CHECK(agoText(r.ui, noon - 3600.0 * 20.0, noon) == "yesterday 16:00");
    CHECK(agoText(r.ui, noon - 3600.0 * 24.0 * 40.0, noon) == "6 May");
    CHECK(agoText(r.ui, noon + 30.0, noon) == "just now");          // a clock that was put back
    r.ui.chinese = true;
    CHECK(agoText(r.ui, noon - 60.0 * 12.0, noon) == "12 分钟前");
    CHECK(agoText(r.ui, noon - 3600.0 * 24.0 * 40.0, noon) == "5 月 6 日");
}

TEST_CASE("what a change was about") {
    Rig r(nullptr);
    makeSong(r);
    const auto after = [&](const std::string& command, Json params) {
        const ProjectPtr before = r.session->document().snapshot();
        r.command(command, std::move(params));
        const ProjectPtr now = r.session->document().snapshot();
        const ProjectDiff d = diffProjects(*before, *now);
        const BarRange bars = barsOf(*now, placeOf(d, *before, *now));
        return changeText(r.ui, d, *before, *now) + (bars.first > 0 ? " @ " + barsText(r.ui, bars.first, bars.last) : std::string());
    };
    CHECK(after("notes_write", {{"clip", r.clip("Bass line").str()}, {"notes", Json::array({Json({{"p", "C3"}, {"at", "3:2"}, {"len", 0.5}})})}}) == "+1 note · Bass line @ bar 3");
    CHECK(after("track_add", {{"name", "Strings"}}) == "new track \"Strings\"");
    CHECK(after("clip_add", {{"track", "Strings"}, {"name", "Pad"}, {"at", "5:1"}, {"length", "4 bars"}}) == "new clip \"Pad\" @ bars 5–8");
    CHECK(after("clip_duplicate", {{"clip", r.clip("Bass line 2").str()}, {"to", "9:1"}}) == "new clip \"Bass line 2\", +8 notes @ bars 9–12");
    CHECK(after("track_set", {{"track", "Bass"}, {"volume", "-6dB"}}) == "volume -6.0 dB · Bass @ bars 1–12");
    CHECK(after("track_set", {{"track", "Bass"}, {"volume", "-7dB"}, {"pan", "20L"}}) == "volume -7.0 dB, pan 20L · Bass @ bars 1–12");
    CHECK(after("track_set", {{"track", "Bass"}, {"volume", "-8dB"}, {"pan", "C"}, {"mute", true}}) == "mix of \"Bass\" @ bars 1–12");
    CHECK(after("track_set", {{"track", Json::array({"Bass", "Keys"})}, {"solo", true}}).rfind("2 tracks mixed", 0) == 0);
    CHECK(after("track_set", {{"track", "Bass"}, {"name", "Low end"}}) == "renamed \"Low end\" @ bars 1–12");
    CHECK(after("track_set", {{"track", "Low end"}, {"color", 5}}) == "settings of \"Low end\" @ bars 1–12");
    CHECK(after("tempo_set", {{"bpm", 96}}) == "tempo");
    CHECK(after("track_remove", {{"track", "Keys"}}) == "deleted track \"Keys\" @ bars 1–8");
    r.ui.chinese = true;
    CHECK(after("clip_remove", {{"clip", r.clip("Pad").str()}}) == "删除片段“Pad” @ 第 5–8 小节");
}

TEST_CASE("names that were said already are not repeated") {
    Rig r(nullptr);
    makeSong(r);
    const auto after = [&](const std::string& command, Json params, const std::string& said) {
        const ProjectPtr before = r.session->document().snapshot();
        r.command(command, std::move(params));
        const ProjectPtr now = r.session->document().snapshot();
        return changeText(r.ui, diffProjects(*before, *now), *before, *now, 1, said);
    };
    const Json notes = {{"clip", r.clip("Bass line").str()}, {"notes", Json::array({Json({{"p", "C3"}, {"at", "3:2"}, {"len", 0.5}})})}};
    CHECK(after("notes_write", notes, "Write notes · Bass line") == "+1 note");
    CHECK(after("track_set", {{"track", "Bass"}, {"volume", "-6dB"}}, "Bass") == "volume -6.0 dB");
    CHECK(after("track_set", {{"track", "Bass"}, {"volume", "-7dB"}}, "Keys") == "volume -7.0 dB · Bass");
    CHECK(after("track_set", {{"track", "Bass"}, {"volume", "-5dB"}, {"pan", "10R"}, {"solo", true}}, "Bass") == "mix");
    CHECK(after("track_add", {{"name", "Strings"}}, "Strings") == "new track");
    r.ui.chinese = true;
    CHECK(after("track_set", {{"track", "Bass"}, {"volume", "-8dB"}}, "Bass") == "音量 -8.0 dB");
    CHECK(after("track_remove", {{"track", "Strings"}}, "Strings") == "删除轨道");
}

TEST_CASE("settings of a device are told by their values as long as there are few") {
    Rig r(nullptr);
    makeSong(r);
    r.command("device_add", {{"track", "Bass"}, {"device", "eq"}});
    const Track& bass = *r.song().findTrack(r.track("Bass"));
    const auto eq = std::find_if(bass.devices.begin(), bass.devices.end(), [](const auto& d) { return d->type == "eq"; });
    REQUIRE(eq != bass.devices.end());
    const std::string id = (*eq)->id.str();
    const auto after = [&](Json params) {
        const ProjectPtr before = r.session->document().snapshot();
        r.command("device_set", {{"device", id}, {"params", std::move(params)}});
        const ProjectPtr now = r.session->document().snapshot();
        return changeText(r.ui, diffProjects(*before, *now), *before, *now, 1, (*before->findDevice(*DeviceId::parse(id))).name);
    };
    CHECK(after({{"b3_gain", -3.5}}) == "Band 3 Gain -3.5 dB");
    CHECK(after({{"b3_gain", -4.5}, {"b3_freq", 2800}}) == "Band 3 Freq 2.80 kHz, Gain -4.5 dB");
    CHECK(after({{"b3_gain", -1.0}, {"b4_gain", 2.0}}) == "Band 3 Gain -1.0 dB, Band 4 Gain 2.0 dB");
    CHECK(after({{"b3_gain", 0.0}, {"b4_gain", 0.0}, {"output", 1.0}}) == "settings");
    r.ui.chinese = true;
    CHECK(after({{"b3_gain", -3.5}}) == "频段 3 增益 -3.5 dB");
}

TEST_CASE("every problem has a sentence in both languages, and a way out") {
    Rig r(nullptr);
    assistant::Setup setup;
    setup.service = assistant::Service::claudeKey;
    for (const char* code : {"no_key", "bad_key", "no_credit", "not_allowed", "no_model", "too_long", "limit", "busy", "offline", "timeout", "bad_request", "not_signed_in", "no_program", "old_program", "failed", "stopped", "refused", "cut_off", "many_steps", "full", "something new"}) {
        INFO(code);
        assistant::Entry e;
        e.kind = assistant::Entry::Kind::notice;
        e.code = code;
        e.text = "what the server said";
        r.ui.chinese = false;
        const auto en = noticeText(r.ui, e, setup);
        r.ui.chinese = true;
        const auto zh = noticeText(r.ui, e, setup);
        CHECK_FALSE(en.title.empty());
        CHECK_FALSE(zh.title.empty());
        CHECK(en.title != zh.title);
        CHECK(en.title.find("what the server said") == std::string::npos);
        CHECK(en.retry != zh.retry);
        CHECK(en.help == zh.help);
        CHECK(en.advice.empty() == zh.advice.empty());
    }
    // The words of the server are shown where ours do not explain it.
    assistant::Entry odd;
    odd.code = "bad_request";
    odd.text = "tools.3: too deep";
    CHECK(noticeText(r.ui, odd, setup).advice == "tools.3: too deep");
}
