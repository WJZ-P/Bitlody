#include "Rig.h"

#include "api/ApiServer.h"
#include "api/commands/support/Paths.h"
#include "core/ProjectJson.h"
#include "core/TempoMap.h"
#include "dsp/Transcription.h"
#include "engine/MediaPool.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <memory>
#include <numbers>
#include <string>
#include <utility>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

struct ProbeRecording {
    explicit ProbeRecording(bool inverted = false) {
        auto signal = AudioData::silence(2, 96000, 48000);
        for (int i = 0; i < 96000; ++i) {
            const double hz = i < 48000 ? 220.0 : 440.0;
            const auto value = static_cast<float>(0.48 * std::sin(2.0 * std::numbers::pi * i * hz / 48000.0));
            signal.channels[0][i] = value;
            signal.channels[1][i] = inverted ? -value : value;
        }
        REQUIRE(writeAudioFile(signal, file.getFile(), "wav32"));
    }
    std::string path() const { return cmd::pathText(file.getFile()); }
    std::string add(Rig& rig) const {
        return rig.ok("media_import", {{"file", path()}, {"name", "Probe"}, {"at", "2"}, {"stretch", "off"}}).at("clip").get<std::string>();
    }
    juce::TemporaryFile file{".wav"};
};

}  // namespace

TEST_CASE("transcribe isolates a dry clip range and keeps evidence and revisions out of undo") {
    Rig r;
    const ProbeRecording recording;
    const auto clip = recording.add(r);
    // The original track cannot be heard in the mix. Its dry signal is still available.
    r.ok("track_mute", {{"track", "Probe"}, {"on", true}});
    const auto before = r.session.document().snapshot();
    const auto steps = r.steps();
    const auto raw = r.ok("transcribe", {{"op", "run"}, {"clip", clip}, {"from", 6}, {"to", 7}, {"sample_start", 1500}, {"sample_count", 64}});
    CHECK(raw.at("model") == "none");
    CHECK(raw.at("sample_total") == 8000);
    CHECK(raw.at("samples").size() == 64);
    CHECK(raw.at("frames").at(2).at("f0_hz").get<double>() == Catch::Approx(440.0).margin(1.0));
    REQUIRE(raw.at("events").size() == 1);
    const auto& event = raw.at("events").front();
    CHECK(event.at("pitch") == 69);
    CHECK(event.at("confidence").is_null());
    const auto revised = r.ok("transcribe", {{"op", "revise"}, {"result_id", raw.at("result_id")},
        {"changes", Json::parse(R"([{"id":1,"pitch":71,"velocity":84,"start_s":0.125,"end_s":0.375}])")}});
    REQUIRE(revised.at("result_id") != raw.at("result_id"));
    CHECK(revised.at("parent_id") == raw.at("result_id"));
    CHECK(revised.at("events").front().at("revised") == true);
    CHECK(r.ok("transcribe", {{"op", "read"}, {"result_id", raw.at("result_id")}}).at("events") == raw.at("events"));
    CHECK(r.steps() == steps);
    CHECK(r.session.document().snapshot() == before);

    const Json request = {{"result_id", revised.at("result_id")}};
    const auto written = r.ok("transcription_apply", request);
    REQUIRE(r.song().tracks.size() == 2);
    CHECK(trackToJson(r.track("Probe")) == trackToJson(*before->tracks.front()));
    const auto& midi = r.clip(written.at("clip").get<std::string>());
    CHECK(midi.start == 6 * kTicksPerBeat);
    CHECK(midi.length == kTicksPerBeat);
    REQUIRE(midi.midi->notes.size() == 1);
    const auto& n = midi.midi->notes.front();
    CHECK(n.start == 240);
    CHECK(n.length == 480);
    CHECK(n.pitch == 71);
    CHECK(n.velocity == 84);
    CHECK(n.chance == 100);
    CHECK(r.ok("transcription_apply", request).at("track") == written.at("track"));
    CHECK(r.steps() == steps + 1);
    REQUIRE(r.session.document().undo());
    CHECK(diffProjects(*before, r.song()).empty());
    REQUIRE(r.session.document().redo());
    CHECK(r.song().tracks.size() == 2);
}

TEST_CASE("transcription reads only the chosen external samples and aligns both endpoints through tempo changes") {
    Rig r;
    const ProbeRecording file(true);
    REQUIRE(r.session.document().edit({"Tempo ramp"}, [](Project& song) -> Result<void> {
        song.tempo = {{0, 120.0, true}, {4 * kTicksPerBeat, 80.0, false}};
        return {};
    }));
    const auto mid = r.ok("transcribe", {{"file", file.path()}, {"channel", "mid"}, {"op", "run"}});
    CHECK(mid.at("total") == 0);
    CHECK(r.fails("transcription_apply", {{"result_id", mid.at("result_id")}}).code == "empty");
    const Json request = {{"op", "run"}, {"source", {{"file", file.path()}}}, {"at", 3.75}, {"start_s", 0.25}, {"end_s", 1.75}, {"channel", "side"}, {"limit", 1}};
    const auto run = r.ok("transcribe", request);
    REQUIRE(run.at("total") == 2);
    CHECK(run.at("events").front().at("pitch") == 57);
    CHECK(run.at("sample_total") == 24000);
    const auto page = r.ok("transcribe", {{"op", "read"}, {"result_id", run.at("result_id")}, {"cursor", run.at("next_cursor")}, {"frame_cursor", 90}});
    CHECK(page.at("events").front().at("pitch") == 69);
    CHECK(page.at("frames").front().at("time_s").get<double>() == Catch::Approx(0.9));
    const auto revised = r.ok("transcribe", {{"op", "revise"}, {"result_id", run.at("result_id")},
        {"changes", Json::parse(R"([{"id":1,"remove":true},{"id":2,"remove":true},{"pitch":65,"velocity":76,"start_s":0.125,"end_s":1.25}])")}});
    const auto result = r.click("transcription_apply", {{"result_id", revised.at("result_id")}});
    const auto& clip = r.clip(result.at("clip").get<std::string>());
    REQUIRE(clip.midi->notes.size() == 1);
    const TempoMap map(r.song());
    const double origin = map.ticksToSeconds(beatsToTicks(3.75));
    CHECK(clip.start == beatsToTicks(3.75));
    CHECK(clip.start + clip.midi->notes[0].start == std::llround(map.secondsToTicks(origin + 0.125)));
    CHECK(clip.start + clip.midi->notes[0].end() == std::llround(map.secondsToTicks(origin + 1.25)));
    CHECK(r.session.editor().clip == clip.id);
    CHECK(r.session.editor().dock == DockTab::pianoRoll);
}

TEST_CASE("transcription rejects stale inputs, bad edits and cancelled jobs without modifying the project") {
    Rig r;
    const ProbeRecording file;
    const auto id = file.add(r);
    const auto raw = r.ok("transcribe", {{"op", "run"}, {"clip", id}, {"bars", "2"}});
    const Json apply = {{"result_id", raw.at("result_id")}};
    SECTION("clip timing changed") {
        r.ok("clip_set", {{"clip", id}, {"reverse", true}});
        CHECK(r.fails("transcription_apply", apply).code == "source_changed");
        const auto reversed = r.ok("transcribe", {{"op", "run"}, {"clip", id}, {"start_s", 0.2}, {"end_s", 0.7}});
        REQUIRE_FALSE(reversed.at("events").empty());
        CHECK(reversed.at("events").front().at("pitch") == 69);
    }
    SECTION("tempo change") {
        REQUIRE(r.session.document().edit({"New tempo"}, [](Project& p) -> Result<void> { p.tempo.front().bpm = 150; return {}; }));
        CHECK(r.fails("transcription_apply", apply).code == "source_changed");
    }
    SECTION("unrelated mixer change") {
        r.ok("track_mute", {{"track", "Probe"}, {"on", true}});
        r.ok("transcription_apply", apply);
        CHECK(r.song().tracks.size() == 2);
    }
    SECTION("project switch") {
        r.session.newSong();
        CHECK(r.fails("transcription_apply", apply).code == "result_missing");
    }
    SECTION("out of range") {
        r.fails("transcribe", {{"clip", id}, {"from", 3}, {"to", 4}});
        r.fails("transcribe", {{"file", file.path()}, {"clip", id}});
        r.fails("transcribe", {{"op", "revise"}, {"result_id", raw.at("result_id")}, {"changes", Json::parse(R"([{"id":1,"end_s":3}])")}});
        r.fails("transcribe", {{"op", "revise"}, {"result_id", raw.at("result_id")}, {"changes", Json::parse(R"([{"id":1,"pitch":20},{"id":1,"remove":true}])")}});
        r.fails("transcribe", {{"op", "revise"}, {"result_id", raw.at("result_id")}, {"changes", Json::parse(R"([{"id":1,"velocity":0}])")}});
    }
    SECTION("cancel") {
        auto call = std::make_shared<CallControl>();
        call->cancelled = true;
        const auto previous = std::exchange(bitlody::detail::currentCallSlot, call);
        const auto cancelled = r.call("transcribe", {{"clip", id}, {"op", "run"}}, Actor::user());
        bitlody::detail::currentCallSlot = previous;
        REQUIRE_FALSE(cancelled);
        CHECK(cancelled.error().code == "cancelled");
    }
}

TEST_CASE("transcription model lookup is offline and import cannot activate an unapproved or damaged model") {
    Rig r;
    const juce::TemporaryFile folder;
    REQUIRE(folder.getFile().createDirectory());
    const auto missing = folder.getFile().getChildFile("does-not-exist.onnx");
    r.session.settings().set("transcription.kongFile", cmd::pathText(missing));
    const auto info = r.ok("transcription_model");
    CHECK(info.at("status") == "missing");
    CHECK(info.at("required_bytes") == 154214207);
    CHECK(info.at("network") == false);
    const ProbeRecording file;
    const auto plan = r.ok("transcribe", {{"op", "plan"}, {"file", file.path()}, {"models", "auto"}});
    CHECK(plan.at("status") == "needs_models");
    CHECK(r.fails("transcribe", {{"op", "run"}, {"file", file.path()}, {"device", "gpu"}}).code == "device_unavailable");
    CHECK(r.fails("transcribe", {{"op", "run"}, {"plan_id", plan.at("plan_id")}, {"start_s", 0.3}}).code == "invalid_params");
    const auto melody = r.ok("transcribe", {{"op", "plan"}, {"file", file.path()}, {"target", "melody"}, {"models", "auto"}});
    CHECK_FALSE(melody.contains("model_info"));
    const auto piano = r.ok("transcribe", {{"op", "plan"}, {"file", file.path()}, {"target", "piano"}});
    CHECK(piano.at("models") == "piano.kong.fp32");
    const auto fallback = r.ok("transcribe", {{"op", "run"}, {"plan_id", plan.at("plan_id")}});
    CHECK(fallback.at("model") == "none");
    CHECK(fallback.at("model_info").at("status") == "missing");
    CHECK(r.fails("transcribe", {{"op", "run"}, {"file", file.path()}, {"model", "piano.kong.fp32"}}).code == "model_missing");
    const juce::TemporaryFile damaged(".onnx");
    REQUIRE(damaged.getFile().replaceWithText("test"));
    const auto local = cmd::pathText(damaged.getFile());
    CHECK(r.fails("transcription_import", {{"file", local}, {"approved", false}}).code == "license_required");
    CHECK(r.fails("transcription_import", {{"file", local}, {"approved", true}}).code == "digest_mismatch");
    CHECK(r.ok("transcription_model").at("status") == "missing");
    CHECK(r.steps() == 0);
    CHECK(folder.getFile().deleteFile());
}

TEST_CASE("pitch evidence rejects invalid samples and preserves onsets of repeated pitches") {
    auto samples = AudioData::silence(1, 16000, 16000);
    const std::atomic<bool> cancelled{false};
    for (int i = 0; i < 16000; ++i)
        if (i < 6400 || i >= 8000) samples.channels[0][i] = static_cast<float>(0.45 * std::sin(i * 2.0 * std::numbers::pi * 440.0 / 16000.0));
    const auto inspected = dsp::inspectPitches(samples, "mid", cancelled);
    REQUIRE(inspected);
    const auto events = dsp::melodyCandidates(*inspected);
    REQUIRE(events.size() == 2);
    CHECK(events[0].pitch == 69);
    CHECK(events[1].pitch == 69);
    CHECK(events[0].end == Catch::Approx(0.4).margin(0.01));
    CHECK(events[1].start == Catch::Approx(0.5).margin(0.01));
    samples.channels[0][0] = std::numeric_limits<float>::quiet_NaN();
    CHECK_FALSE(dsp::inspectPitches(samples, "mid", cancelled));
}
