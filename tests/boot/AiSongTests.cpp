// The whole program without a window and a sound card: an AI writes a little song with the tools it gets over MCP,
// the song is saved and opened again, and what comes out of the renderer is music, the same both times.
#include "api/Session.h"
#include "dsp/Analysis.h"
#include "engine/Engine.h"

#include <juce_events/juce_events.h>

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace bitlody;

namespace {

SessionOptions quiet() {
    SessionOptions o;
    o.openAudioDevice = false;
    o.startServer = false;
    return o;
}

bool waitFor(const std::function<bool()>& there, int seconds = 120) {
    for (int i = 0; i < seconds * 100 && !there(); ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil(10);
    return there();
}

struct Studio {
    juce::ScopedJuceInitialiser_GUI init;
    std::unique_ptr<Session> session = createSession(quiet());
    juce::File folder = juce::File::createTempFile("bitlody-song");
    std::string text;

    Studio() { folder.createDirectory(); }
    ~Studio() {
        session.reset();                                // lets go of the files
        folder.deleteRecursively();
    }

    // As an AI over MCP: the same way through the session, with JSON as it arrives there.
    Json call(const std::string& tool, const char* params) {
        const auto answer = std::make_shared<std::optional<CommandResult>>();
        session->runAs(Actor::ai("Composer"), {}, tool, Json::parse(params), [answer](CommandResult r) { *answer = std::move(r); });
        REQUIRE(waitFor([&] { return answer->has_value(); }));
        const CommandResult& r = **answer;
        INFO(tool << " " << params << "\n" << (r ? std::string() : r.error().message + " " + r.error().hint));
        REQUIRE(r.ok());
        text = r->text;
        return r->data;
    }

    AudioData render(std::vector<TrackId> only = {}) {
        RenderRequest request;
        request.only = std::move(only);
        std::optional<Result<RenderResult>> result;
        const auto job = session->engine().render(request, [&](Result<RenderResult> r) { result = std::move(r); });
        REQUIRE(waitFor([&] { return result.has_value(); }));
        INFO((*result ? std::string() : result->error().message));
        REQUIRE(result->ok());
        for (const auto& w : (*result)->warnings) UNSCOPED_INFO(w);
        CHECK((*result)->warnings.empty());
        return std::move((*result)->mix);
    }
};

// Four instruments, eight bars, a return with reverb and a filter that opens.
void writeSong(Studio& s) {
    s.call("song_edit", R"({"ops":[{"op":"tempo","bpm":120},{"op":"key","key":"A minor"}]})");
    s.call("track_edit", R"({"ops":[
        {"op":"add","name":"Drums","sound":"drums"},
        {"op":"add","name":"Bass","sound":"poly","volume":"-6dB"},
        {"op":"add","name":"Keys","sound":"fm","volume":"-10dB","pan":"20L"},
        {"op":"add","name":"Lead","sound":"chip","volume":"-9dB","pan":"15R"},
        {"op":"add","name":"Space","type":"return","sound":"reverb"}]})");
    s.call("notes_write", R"({"text":"[Drums]\nkick/16: X--- ---- X--- ---- | %x7\nsnare/16: ---- X--- ---- X--- | %x7\nhat/16: x-x- x-x- x-x- x-x- | %x7\n[Bass]\nbass/8: A1 - A1 A2 - A1 G1 A1 | % | F1 - F1 F2 - F1 E1 F1 | % | C2 - C2 C3 - C2 B1 C2 | % | G1 - G1 G2 - G1 F1 G1 | %\n[Keys]\nchords/2: Am7 _ | _ _ | Fmaj7 _ | _ _ | C _ | _ _ | G _ | _ _\n[Lead]\nlead/8: E5:2 D5 C5 A4:4 | C5:2 D5 E5 G5:4 | A5:3 G5 F5:2 E5:2 | C5:8 | E5:2 F5 G5 C6:4 | B5:2 A5 G5 E5:4 | D5:3 E5 F5:2 G5:2 | G5:8"})");
    s.call("track_edit", R"({"ops":[{"op":"set","track":"Keys","sends":{"Space":"-12dB"}},{"op":"set","track":"Lead","sends":{"Space":"-15dB"}}]})");
    s.call("device_edit", R"({"ops":[{"op":"add","track":"Bass","device":"compressor","sidechain":"Drums"},{"op":"add","track":"Keys","device":"eq"}]})");
    s.call("automation_write", R"({"ops":[{"op":"shape","track":"Lead","param":"volume","shape":"ramp","bars":"1-2","from":"-20dB","to":"-9dB"}]})");
}

double largestDifference(const AudioData& a, const AudioData& b) {
    if (a.numChannels() != b.numChannels() || a.frames() != b.frames()) return 1.0e9;
    double worst = 0.0;
    for (int c = 0; c < a.numChannels(); ++c)
        for (std::int64_t i = 0; i < a.frames(); ++i) worst = std::max(worst, static_cast<double>(std::abs(a.channel(c)[i] - b.channel(c)[i])));
    return worst;
}

}  // namespace

TEST_CASE("an AI writes a song that can be heard, saved and opened again") {
    Studio s;
    writeSong(s);
    const Project& song = s.session->document().project();
    REQUIRE(song.tracks.size() == 5);

    const AudioData mix = s.render();
    CHECK(mix.numChannels() == 2);
    CHECK(mix.seconds() >= 16.0);                       // eight bars at 120 BPM, and what the reverb adds
    CHECK(mix.seconds() < 25.0);
    const auto report = dsp::analyse(mix);
    INFO("mix: " << report.integratedLufs << " LUFS, true peak " << report.truePeakDb << " dBTP");
    CHECK(report.invalidSamples == 0);
    CHECK(report.integratedLufs > -30.0);
    CHECK(report.integratedLufs < -6.0);
    CHECK(std::abs(report.dcOffset) < 0.01);
    CHECK(report.leadingSilence < 0.1);

    // Every part is there on its own.
    for (const auto& t : song.tracks) {
        if (t->type != TrackType::instrument) continue;
        const auto alone = dsp::analyse(s.render({t->id}));
        INFO(t->name << ": " << alone.integratedLufs << " LUFS");
        CHECK(alone.integratedLufs > -40.0);
    }

    // What the AI is told about it.
    s.call("analyze", "{}");
    INFO(s.text);
    CHECK(s.text.find("LUFS") != std::string::npos);
    CHECK(s.text.find("Bass") != std::string::npos);

    // The same song from its file, in a program that was just started.
    const auto file = s.folder.getChildFile(juce::String::fromUTF8("夜 班 车.bitlody"));
    REQUIRE(s.session->saveSong(file));
    CHECK_FALSE(s.session->document().isModified());
    Studio again;
    REQUIRE(again.session->openSong(file));
    const AudioData same = again.render();
    CHECK(largestDifference(mix, same) < 1.0e-5);
}

TEST_CASE("what an AI did in one turn is taken back in one step") {
    Studio s;
    REQUIRE(s.session->run("track_add", {{"name", "Mine"}}));
    const auto before = s.session->document().snapshot();
    s.call("history", R"({"action":"begin","name":"a whole song"})");
    writeSong(s);
    s.call("history", R"({"action":"end"})");
    CHECK(s.session->document().project().tracks.size() == 6);
    REQUIRE(s.session->run("track_set", {{"track", "Mine"}, {"volume", "-3dB"}}));      // the user goes on working

    s.call("history", R"({"action":"list"})");
    INFO(s.text);
    const auto at = s.text.find("turn u");              // `turn u1 "a whole song" by you`
    REQUIRE(at != std::string::npos);
    const std::string turn = s.text.substr(at + 5, s.text.find(' ', at + 5) - at - 5);
    s.call("history", ("{\"action\":\"revert\",\"id\":\"" + turn + "\"}").c_str());
    const Project& now = s.session->document().project();
    REQUIRE(now.tracks.size() == 1);
    CHECK(now.tracks[0]->name == "Mine");
    CHECK(now.tracks[0]->volumeDb == -3.0);             // the work of the user is still there
    CHECK(now.tempo.size() == before->tempo.size());
    CHECK(now.tempo[0].bpm == before->tempo[0].bpm);
    CHECK(now.key.root == before->key.root);
}

TEST_CASE("exporting writes the file that was asked for") {
    Studio s;
    writeSong(s);
    const auto file = s.folder.getChildFile(juce::String::fromUTF8("导出 1.wav"));
    s.call("export_audio", Json{{"file", file.getFullPathName().replaceCharacter('\\', '/').toStdString()}}.dump().c_str());
    INFO(s.text);
    REQUIRE(file.existsAsFile());
    const auto audio = s.session->engine().media().loadFile(file);
    REQUIRE(audio != nullptr);
    CHECK(audio->sampleRate == 48000.0);
    CHECK(audio->seconds() >= 16.0);
    CHECK(dsp::analyse(*audio).integratedLufs > -30.0);
}

TEST_CASE("the song plays in real time") {
    Studio s;
    writeSong(s);
    Engine& engine = s.session->engine();
    engine.setPosition(0);
    engine.play();
    double loudest = 0.0;
    for (int i = 0; i < 400; ++i) {
        std::array<float, 512> left{}, right{};
        engine.pump(512, left.data(), right.data());
        for (const float v : left) loudest = std::max(loudest, static_cast<double>(std::abs(v)));
        if (i % 40 == 0) juce::MessageManager::getInstance()->runDispatchLoopUntil(1);
    }
    CHECK(loudest > 0.02);
    CHECK(loudest < 2.0);
    CHECK(engine.transport().playing);
    CHECK(engine.transport().seconds > 3.5);
    CHECK(engine.masterMeter().peakL > 0.0f);
    engine.stop();
    for (int i = 0; i < 20; ++i) engine.pump(512);
    CHECK_FALSE(engine.transport().playing);
}
