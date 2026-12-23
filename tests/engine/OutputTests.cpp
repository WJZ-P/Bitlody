// The connection to the audio hardware: opening, losing and changing devices, and what the callback does.
#include "EngineRig.h"
#include "FakeAudio.h"
#include "engine/live/AudioOutput.h"
#include "engine/live/LiveInput.h"
#include "engine/live/Playback.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <random>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;
using namespace bitlody::engine;
using Catch::Matchers::WithinAbs;

namespace {

// AudioOutput with the fake driver and a Playback that has nothing to play.
struct OutputRig {
    explicit OutputRig(const juce::File& settings = {}) : output(playback, settings, [this](const Playback::Format& f, const juce::AudioWorkgroup&) {
        formats.push_back(f);
        const Playback::Pause pause(playback);
        const Project song = emptySong();
        playback.restart(pause, f, PlanBuilder().build({song, f.sampleRate}));
    }) {
        auto type = std::make_unique<FakeDriver>();
        driver = type.get();
        output.manager().addAudioDeviceType(std::move(type));
    }
    void changed() {
        driver->changed();
        waitFor([] { return false; }, 0.03);        // the manager tells about it through the message loop
    }
    juce::String device() { return output.manager().getAudioDeviceSetup().outputDeviceName; }

    std::vector<Playback::Format> formats;
    Playback playback;
    AudioOutput output;
    FakeDriver* driver = nullptr;
};

}  // namespace

TEST_CASE("The default output is opened with low latency") {
    OutputRig rig;
    CHECK_FALSE(rig.output.running());
    CHECK_FALSE(rig.output.ticking());
    rig.output.open();
    CHECK(rig.output.running());
    CHECK(rig.output.error().empty());
    CHECK(rig.device() == "Speakers");
    REQUIRE(rig.formats.size() == 1);
    CHECK(rig.formats[0].sampleRate == 48000.0);
    CHECK(rig.formats[0].blockFrames == 256);
    CHECK(rig.formats[0].outputLatency == 256);
    CHECK(rig.output.inputs() == 0);                // nobody is listened to
    CHECK(rig.driver->current->input.isEmpty());
    const auto out = rig.driver->tick();
    CHECK(out.l == std::vector<float>(256, 0.0f));
}

TEST_CASE("Without an output a clock keeps the song running") {
    OutputRig rig;
    rig.driver->outputs.clear();
    rig.driver->inputs.clear();
    rig.output.open();
    CHECK_FALSE(rig.output.running());
    CHECK(rig.output.ticking());
    CHECK(rig.output.error().find("no audio output") != std::string::npos);
    TransportOrder order;
    order.playing = true;
    order.start = 1;
    rig.playback.order(order);
    CHECK(waitFor([&] { return rig.playback.state().at.seconds > 0.1; }, 2.0));
    // Headphones are connected: they take over where the song is.
    rig.driver->outputs.add("Headphones");
    rig.changed();
    CHECK(rig.output.running());
    CHECK(rig.output.error().empty());
    CHECK(rig.device() == "Headphones");
    CHECK(rig.playback.state().playing);
    CHECK(rig.playback.state().at.seconds > 0.1);
}

TEST_CASE("An output that cannot be opened is explained") {
    OutputRig rig;
    rig.driver->broken = {"Speakers", "Headphones"};
    rig.output.open();
    CHECK_FALSE(rig.output.running());
    CHECK(rig.output.ticking());
    const auto text = rig.output.error();
    CHECK(text.find("is busy") != std::string::npos);
    CHECK(text.find("..") == std::string::npos);
    CHECK(text.find("another output") != std::string::npos);
}

TEST_CASE("The default output is followed until the user has chosen one") {
    const TempFolder folder;
    {
        OutputRig rig(folder.file());
        rig.output.open();
        rig.driver->standard = 1;                   // the system uses the headphones now
        rig.changed();
        CHECK(rig.device() == "Headphones");
        CHECK(rig.formats.back().blockFrames == 256);
        rig.driver->standard = 0;
        rig.changed();
        CHECK(rig.device() == "Speakers");
        CHECK_FALSE((folder / "audio-device.xml").exists());

        auto setup = rig.output.manager().getAudioDeviceSetup();
        setup.outputDeviceName = "Headphones";
        setup.sampleRate = 44100.0;
        setup.bufferSize = 128;
        CHECK(rig.output.manager().setAudioDeviceSetup(setup, true).isEmpty());
        waitFor([] { return false; }, 0.03);
        CHECK((folder / "audio-device.xml").existsAsFile());
        CHECK(rig.formats.back().sampleRate == 44100.0);
        rig.driver->outputs.add("Monitor");
        rig.driver->standard = 2;
        rig.changed();
        CHECK(rig.device() == "Headphones");        // a choice is kept
        // The chosen one is unplugged and comes back.
        rig.driver->outputs.removeString("Headphones");
        rig.driver->standard = 0;
        rig.changed();
        CHECK(rig.output.running());
        CHECK(rig.device() == "Speakers");
        rig.driver->outputs.add("Headphones");
        rig.changed();
        CHECK(rig.device() == "Headphones");
    }
    OutputRig next(folder.file());                  // the next start of the program
    next.output.open();
    CHECK(next.device() == "Headphones");
    CHECK(next.formats.back().sampleRate == 44100.0);
    CHECK(next.formats.back().blockFrames == 128);
}

TEST_CASE("While something is recorded the device stays") {
    OutputRig rig;
    rig.output.open();
    rig.output.hold(true);
    rig.driver->standard = 1;
    rig.changed();
    CHECK(rig.device() == "Speakers");
    rig.output.hold(false);
    CHECK(rig.device() == "Headphones");
}

TEST_CASE("Audio inputs are opened on demand") {
    OutputRig rig;
    rig.output.open();
    rig.output.needInputs(true);
    CHECK(rig.output.inputs() == 2);
    CHECK(rig.output.inputError().empty());
    CHECK(rig.driver->current->input == "Microphone");
    CHECK(rig.device() == "Speakers");
    rig.output.needInputs(false);
    CHECK(rig.output.inputs() == 0);
    CHECK(rig.driver->current->input.isEmpty());
    // One that does not work leaves the output alone.
    rig.driver->broken = {"Microphone"};
    rig.output.needInputs(true);
    CHECK(rig.output.inputs() == 0);
    CHECK(rig.output.running());
    CHECK(rig.output.error().empty());
    CHECK(rig.output.inputError().find("Microphone") != std::string::npos);
    rig.driver->inputs.clear();
    rig.output.needInputs(true);
    CHECK(rig.output.inputError().find("no audio input") != std::string::npos);
}

TEST_CASE("Mono outputs get both sides, further channels stay silent") {
    Project p = emptySong();
    p.editTrack(addPart(p, "hold", {note(0, 64)}))->pan = -1.0;
    EngineRig rig(p);
    auto type = std::make_unique<FakeDriver>();
    auto* driver = type.get();
    driver->outputChannels = 1;
    rig.engine.audioDevices().addAudioDeviceType(std::move(type));
    auto setup = rig.engine.audioDevices().getAudioDeviceSetup();
    setup.outputDeviceName = "Speakers";
    setup.bufferSize = 128;
    REQUIRE(rig.engine.audioDevices().setAudioDeviceSetup(setup, true).isEmpty());
    CHECK(rig.engine.blockSize() == 128);
    rig.engine.play();
    CHECK_THAT(driver->run(1000).l.back(), WithinAbs(0.125 * std::sqrt(0.5), 1.0e-6));

    driver->outputChannels = 4;
    setup.outputDeviceName = "Headphones";
    setup.useDefaultOutputChannels = false;
    setup.outputChannels.setRange(0, 4, true);
    REQUIRE(rig.engine.audioDevices().setAudioDeviceSetup(setup, true).isEmpty());
    REQUIRE(driver->current != nullptr);
    std::vector<std::vector<float>> out(4, std::vector<float>(128, 7.0f));
    std::vector<float*> pointers;
    for (auto& c : out) pointers.push_back(c.data());
    driver->current->callback->audioDeviceIOCallbackWithContext(nullptr, 0, pointers.data(), 4, 128, {});
    CHECK(out[2] == std::vector<float>(128, 0.0f));
    CHECK(out[3] == std::vector<float>(128, 0.0f));
    CHECK(out[1] == std::vector<float>(128, 0.0f));     // panned to the left
}

TEST_CASE("The song goes on when the device or its sample rate changes") {
    Project p = emptySong();
    addPart(p, "impulse", {note(0, 0.5), note(1, 0.5), note(2, 0.5), note(3, 0.5)});
    EngineRig rig(p);
    auto type = std::make_unique<FakeDriver>();
    auto* driver = type.get();
    rig.engine.audioDevices().addAudioDeviceType(std::move(type));
    auto setup = rig.engine.audioDevices().getAudioDeviceSetup();
    setup.outputDeviceName = "Speakers";
    setup.bufferSize = 256;
    setup.sampleRate = 48000.0;
    REQUIRE(rig.engine.audioDevices().setAudioDeviceSetup(setup, true).isEmpty());
    rig.engine.play();
    CHECK(hits(driver->run(36096).l) == std::vector<int>{0, 24000});       // up to beat 1.504
    setup.sampleRate = 96000.0;
    setup.bufferSize = 512;
    REQUIRE(rig.engine.audioDevices().setAudioDeviceSetup(setup, true).isEmpty());
    CHECK(rig.engine.sampleRate() == 96000.0);
    CHECK(rig.engine.transport().playing);
    CHECK(hits(driver->run(90000).l) == std::vector<int>{96000 - 72192, 144000 - 72192});
    CHECK(rig.engine.latencyMs() == Catch::Approx(256.0 / 96.0));
    // While a device runs, pump() leaves the music to it.
    const auto pumped = rig.run(48000);
    CHECK(hits(pumped.l).empty());
}

TEST_CASE("Notes from keyboards sound a constant time after they were played") {
    // Callbacks begin up to three milliseconds late, notes arrive at any time.
    constexpr double kRate = 48000.0;
    constexpr int kBlock = 256;
    LiveInput input;
    input.restart(kRate, kBlock);
    LiveInput::Events events;
    std::mt19937 random(3);
    std::uniform_real_distribution<double> late(0.0, 0.003), pause(0.02, 0.07);
    LiveEvent press;
    press.event.type = Event::Type::noteOn;
    CHECK(input.take(100.0, kBlock, events) == 2);      // after a restart all keys are released
    std::vector<double> sent, delays;
    double next = 101.0;
    for (int block = 1; block < 6000; ++block) {
        const double began = 100.0 + block * kBlock / kRate + late(random);
        for (; next < began; next += pause(random)) {
            input.push(press, next);
            sent.push_back(next);
        }
        const int count = input.take(began, kBlock, events);
        for (int i = 0; i < count; ++i) {
            const int frame = events[static_cast<std::size_t>(i)].event.frame;
            CHECK((frame >= 0 && frame < kBlock));
            delays.push_back(block * kBlock + frame - (sent[delays.size()] - 100.0) * kRate);
        }
    }
    CHECK(delays.size() + 1 >= sent.size());
    REQUIRE(delays.size() > 500);
    double mean = 0.0, spread = 0.0;
    for (const double d : delays) mean += d / static_cast<double>(delays.size());
    for (const double d : delays) spread += (d - mean) * (d - mean) / static_cast<double>(delays.size());
    CHECK(std::sqrt(spread) < 0.0003 * kRate);
    CHECK(mean > kBlock - 0.003 * kRate);
    CHECK(mean <= kBlock);
}

TEST_CASE("Live events are never lost in a way that leaves a key down") {
    LiveInput input;
    input.restart(48000.0, 256);
    LiveInput::Events events;
    (void)input.take(1.0, 256, events);
    LiveEvent press;
    press.event.type = Event::Type::noteOn;
    input.push(press, 5000.0);                          // a clock that is wrong does not hold up the others
    input.push(press, 0.0);
    CHECK(input.take(1.005, 256, events) == 2);
    CHECK(events[0].event.frame == 255);
    // More than fit: afterwards everything is released.
    for (int i = 0; i < 3000; ++i) input.push(press, 0.0);
    CHECK(input.take(0.0, 256, events) == LiveInput::kMostEvents);
    CHECK(events[0].track == LiveEvent::kReleaseLive);
    CHECK(events[1].track == LiveEvent::kReleaseAuditioned);
    int rest = 0;
    while (const int count = input.take(0.0, 256, events)) rest += count;
    CHECK(rest < 1024);
}
