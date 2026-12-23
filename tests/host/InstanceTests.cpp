// The wrapper around a plug-in, with a fake plug-in that lives in this program.
#include "Support.h"

#include <limits>
#include <stdexcept>
#include <thread>

using namespace bitlody;
using namespace bitlody::testing;
using Catch::Approx;
using Set = juce::AudioChannelSet;
using Layout = juce::AudioProcessor::BusesLayout;
using Buses = FakePlugin::Buses;

namespace {

struct Rig {
    FakePlugin* fake;
    std::unique_ptr<PluginProcessor> device;
    explicit Rig(const Buses& buses, const std::function<void(FakePlugin&)>& setup = {}, double rate = 48000, int frames = 256) {
        auto plugin = std::make_unique<FakePlugin>(buses);
        fake = plugin.get();
        if (setup) setup(*plugin);
        device = host::wrapPlugin(std::move(plugin));
        device->prepare(rate, frames);
    }
};

void amplify(juce::AudioBuffer<float>& audio, float gain) { audio.applyGain(gain); }

}  // namespace

TEST_CASE("audio passes in blocks of any size without allocations") {
    std::vector<int> sizes;
    sizes.reserve(100);
    Rig rig(FakePlugin::stereoEffect(), [&](FakePlugin& f) { f.onProcess = [&](auto& audio, auto&) { sizes.push_back(audio.getNumSamples()); amplify(audio, 2.0f); }; });
    Audio audio(1000);
    for (std::size_t i = 0; i < 1000; ++i) { audio.left[i] = static_cast<float>(i); audio.right[i] = -1.0f; }
    // Values above 100 would count as a defect, so scale down.
    for (auto& x : audio.left) x *= 0.01f;
    ProcessInfo info;
    EventBuffer events;
    int done = 0;
    {
        const NoHeapScope guard;
        for (const int n : {1, 7, 256, 736}) {      // the last one is more than was prepared for
            info.frames = n;
            rig.device->process(info, events, audio.left.data() + done, audio.right.data() + done);
            done += n;
        }
        info.frames = 0;
        rig.device->process(info, events, audio.left.data(), audio.right.data());
        CHECK(guard.count() == 0);
    }
    for (std::size_t i = 0; i < 1000; ++i) REQUIRE(audio.left[i] == Approx(0.02f * static_cast<float>(i)));
    CHECK(audio.right[999] == -2.0f);
    CHECK(sizes == std::vector<int>{1, 7, 256, 256, 256, 224});
    CHECK(rig.device->visuals.peakR.load() == 2.0f);
    CHECK(rig.device->visuals.output.written() == 1000);
}

TEST_CASE("plug-ins with other channels than stereo") {
    SECTION("mono effect: hears the middle, plays on both sides") {
        Rig rig(Buses().withInput("In", Set::mono(), true).withOutput("Out", Set::mono(), true),
                [](FakePlugin& f) { f.supports = [](const Layout& l) { return l.getMainInputChannelSet() == Set::mono() && l.getMainOutputChannelSet() == Set::mono(); }; });
        CHECK(rig.fake->getTotalNumInputChannels() == 1);
        Audio audio(300);
        std::fill(audio.left.begin(), audio.left.end(), 1.0f);
        play(*rig.device, audio);
        CHECK(audio.left[299] == 0.5f);
        CHECK(audio.right[299] == 0.5f);
    }
    SECTION("mono in, stereo out") {
        Rig rig(Buses().withInput("In", Set::mono(), true).withOutput("Out", Set::mono(), true), [](FakePlugin& f) {
            f.supports = [](const Layout& l) { return l.getMainInputChannelSet() == Set::mono(); };
            f.onProcess = [](auto& a, auto&) { a.copyFrom(1, 0, a, 0, 0, a.getNumSamples()); a.applyGain(1, 0, a.getNumSamples(), -1.0f); };
        });
        Audio audio(300, 0.25f);
        play(*rig.device, audio);
        CHECK(audio.left[299] == 0.25f);
        CHECK(audio.right[299] == -0.25f);
    }
    SECTION("surround only: the front speakers") {
        const auto surround = Set::create5point1();
        Rig rig(Buses().withInput("In", surround, true).withOutput("Out", surround, true), [&](FakePlugin& f) {
            f.supports = [surround](const Layout& l) { return l.getMainOutputChannelSet() == surround; };
            f.onProcess = [](auto& a, auto&) { for (int c = 2; c < 6; ++c) CHECK(a.getMagnitude(c, 0, a.getNumSamples()) == 0.0f); };
        });
        Audio audio(300, 0.25f);
        play(*rig.device, audio);
        CHECK(audio.left[10] == 0.25f);
    }
    SECTION("an instrument whose extra outputs cannot be switched off loses nothing") {
        Rig rig(Buses().withOutput("Main", Set::stereo(), true).withOutput("Kick", Set::mono(), true).withOutput("Snare", Set::stereo(), true), [](FakePlugin& f) {
            f.instrument = true;
            f.supports = [](const Layout& l) { return !l.outputBuses[1].isDisabled() && !l.outputBuses[2].isDisabled(); };
            f.onProcess = [](auto& a, auto&) { for (int c = 0; c < 5; ++c) juce::FloatVectorOperations::fill(a.getWritePointer(c), static_cast<float>(1 << c), a.getNumSamples()); };
        });
        Audio audio(100, 9.0f);
        play(*rig.device, audio);
        CHECK(audio.left[50] == 1.0f + 4.0f + 8.0f);
        CHECK(audio.right[50] == 2.0f + 4.0f + 16.0f);
    }
    SECTION("extra outputs are switched off where possible") {
        Rig rig(Buses().withOutput("Main", Set::stereo(), true).withOutput("Kick", Set::mono(), true), [](FakePlugin& f) { f.instrument = true; });
        CHECK(rig.fake->getTotalNumOutputChannels() == 2);
    }
    SECTION("more channels than a small AudioBuffer holds without allocating") {
        const auto many = Set::discreteChannels(48);
        Rig rig(Buses().withOutput("Out", many, true), [&](FakePlugin& f) { f.instrument = true; f.supports = [many](const Layout& l) { return l.getMainOutputChannelSet() == many; }; });
        Audio audio(256);
        EventBuffer events;
        ProcessInfo info;
        info.frames = 256;
        const NoHeapScope guard;
        rig.device->process(info, events, audio.left.data(), audio.right.data());
        CHECK(guard.count() == 0);
    }
    SECTION("an analyser without outputs leaves the signal alone") {
        Rig rig(Buses().withInput("In", Set::stereo(), true));
        Audio audio(300, 0.25f);
        play(*rig.device, audio);
        CHECK(audio.peak() == 0.25f);
    }
}

TEST_CASE("the sidechain input exists only while a track is connected to it") {
    const auto buses = FakePlugin::stereoEffect().withInput("Sidechain", Set::stereo(), true);
    float heard = -1.0f;
    Rig rig(buses, [&](FakePlugin& f) { f.onProcess = [&heard, &f](auto& a, auto&) { heard = f.getBusCount(true) > 1 && f.getChannelCountOfBus(true, 1) == 2 ? a.getSample(3, 5) : -1.0f; }; });
    const std::vector<float> side(300, 0.5f), sideRight(300, 0.75f);
    ProcessInfo info;
    info.sidechainL = side.data();
    info.sidechainR = sideRight.data();
    Audio audio(256, 0.1f);
    play(*rig.device, audio, {}, 256, info);
    CHECK(heard == -1.0f);

    rig.device->setState(Json{{"sidechain", "t3"}}, {});
    play(*rig.device, audio, {}, 256, info);
    CHECK(heard == 0.75f);
    info.sidechainR = nullptr;      // mono
    play(*rig.device, audio, {}, 256, info);
    CHECK(heard == 0.5f);
    info.sidechainL = nullptr;      // the other track is gone
    play(*rig.device, audio, {}, 256, info);
    CHECK(heard == 0.0f);

    // From another thread the change waits for the message thread.
    std::thread([&] { rig.device->setState(Json{{"sidechain", ""}}, {}); }).join();
    CHECK(pumpUntil([&] { return rig.fake->getChannelCountOfBus(true, 1) == 0; }));
    play(*rig.device, audio, {}, 256, info);
    CHECK(heard == -1.0f);
    rig.device->setState(Json(), {});
    rig.device->setState(Json{{"sidechain", 5}}, {});       // nonsense
    CHECK(rig.fake->getChannelCountOfBus(true, 1) == 0);
}

TEST_CASE("sidechain in blocks larger than prepared stays aligned") {
    Rig rig(FakePlugin::stereoEffect().withInput("Sidechain", Set::stereo(), true), [](FakePlugin& f) {
        f.onProcess = [&f](auto& a, auto&) { if (f.getTotalNumInputChannels() == 4) a.copyFrom(0, 0, a, 2, 0, a.getNumSamples()); };
    }, 48000, 64);
    rig.device->setState(Json{{"sidechain", "t3"}}, {});
    std::vector<float> side(200);
    for (std::size_t i = 0; i < side.size(); ++i) side[i] = static_cast<float>(i) * 0.01f;
    ProcessInfo info;
    info.sidechainL = side.data();
    info.frames = 200;
    Audio audio(200);
    EventBuffer events;
    rig.device->process(info, events, audio.left.data(), audio.right.data());
    CHECK(audio.left == side);
}

TEST_CASE("instruments replace the audio and get their notes in time") {
    std::vector<std::pair<int, juce::String>> heard;
    Rig rig(FakePlugin::stereoSynth(), [&](FakePlugin& f) {
        f.instrument = f.midiIn = true;
        f.onProcess = [&](auto& audio, auto& midi) {
            for (const auto m : midi) heard.push_back({m.samplePosition, m.getMessage().getDescription()});
            juce::FloatVectorOperations::fill(audio.getWritePointer(0), 0.5f, audio.getNumSamples());
        };
    });
    Audio audio(600, 7.0f);
    EventBuffer events;
    events.add(noteOn(60, 1.0f, 10));
    events.add(noteOff(60, 300));
    events.add(noteOn(61, 0.0f, 599));      // velocity 0 would mean "off"
    events.add(noteOn(62, 0.5f, 5000));     // beyond the block: as late as possible
    ProcessInfo info;
    info.frames = 600;
    rig.device->process(info, events, audio.left.data(), audio.right.data());
    CHECK(audio.left[0] == 0.5f);
    CHECK(audio.right[599] == 0.0f);
    REQUIRE(heard.size() == 4);
    CHECK(heard[0].first == 10);
    CHECK(heard[1].first == 300 - 256);
    CHECK(heard[1].second.startsWith("Note off C3"));
    CHECK(heard[2].first == 599 - 512);
    CHECK(heard[2].second.contains("Velocity 1 "));
    CHECK(heard[3].first == 599 - 512);
}

TEST_CASE("the conversion of a full event buffer does not allocate") {
    Rig rig(FakePlugin::stereoSynth(), [](FakePlugin& f) { f.instrument = f.midiIn = true; });
    EventBuffer events;
    ProcessInfo info;
    info.frames = 256;
    Audio audio(256);
    for (int round = 0; round < 3; ++round) {
        events.clear();
        for (int i = 0; i < EventBuffer::kCapacity; ++i) {
            auto e = i % 3 == 2 ? Event{Event::Type::allSoundOff, 0, static_cast<std::uint8_t>(i % 16), i / 4, 0.0f, 0} : noteOn(i % 128, 0.5f, i / 4, static_cast<std::uint32_t>(i + 1), i % 16);
            events.add(e);
        }
        const NoHeapScope guard;
        rig.device->process(info, events, audio.left.data(), audio.right.data());
        CHECK(guard.count() == 0);
    }
}

TEST_CASE("broken samples never reach the mix") {
    float value = 0.5f;
    Rig rig(FakePlugin::stereoEffect(), [&](FakePlugin& f) { f.onProcess = [&](auto& a, auto&) { a.setSample(1, 17, value); }; });
    Audio audio(256, 0.25f);
    const auto run = [&](float v) {
        value = v;
        audio = Audio(256, 0.25f);
        play(*rig.device, audio);
        return audio.peak();
    };
    CHECK(run(0.5f) == 0.5f);
    CHECK(rig.fake->resets == 0);
    CHECK(run(std::numeric_limits<float>::quiet_NaN()) == 0.0f);
    CHECK(rig.device->visuals.values[0].load() == 1.0f);
    CHECK(run(0.5f) == 0.5f);                                               // back at once
    CHECK(rig.fake->resets == 1);                                           // after its filters were cleared
    CHECK(run(std::numeric_limits<float>::infinity()) == 0.0f);
    CHECK(run(-1.0e20f) == 0.0f);
    CHECK(run(50.0f) == 50.0f);                                             // very loud is not broken
    CHECK(rig.fake->resets == 2);                                           // one run of bad blocks, one clearing

    SECTION("nor does the plug-in get those of the device before it") {
        float worst = 0.0f;
        rig.fake->onProcess = [&](auto& a, auto&) { for (int i = 0; i < a.getNumSamples(); ++i) worst = std::isfinite(a.getSample(0, i)) ? std::max(worst, std::abs(a.getSample(0, i))) : 1.0e9f; };
        audio = Audio(256, 0.25f);
        audio.left[3] = std::numeric_limits<float>::quiet_NaN();
        audio.left[4] = std::numeric_limits<float>::infinity();
        play(*rig.device, audio);
        CHECK(worst == 0.25f);
    }
}

TEST_CASE("exceptions are caught and a plug-in that keeps failing is left alone") {
    bool broken = true;
    Rig rig(FakePlugin::stereoEffect(), [&](FakePlugin& f) { f.onProcess = [&](auto&, auto&) { if (broken) throw std::runtime_error("no"); }; });
    const auto run = [&] {
        Audio audio(256, 0.25f);
        play(*rig.device, audio);
        return audio.peak();
    };
    CHECK(run() == 0.0f);
    broken = false;
    CHECK(run() == 0.25f);
    broken = true;
    for (int i = 0; i < 20; ++i) CHECK(run() == 0.0f);
    CHECK(rig.fake->blocks == 2 + 8);
    broken = false;
    CHECK(run() == 0.0f);
    rig.device->prepare(48000, 256);
    CHECK(run() == 0.25f);
}

TEST_CASE("parameters are described for people, automation and AIs") {
    Rig rig(FakePlugin::stereoEffect(), [](FakePlugin& f) {
        auto& cutoff = f.addParameter("4711", " Cutoff ");
        cutoff.label = "Hz";
        cutoff.def = 0.25f;
        cutoff.value = 0.75f;
        cutoff.text = [](float v) { return juce::String(20.0f + v * 980.0f, 5); };
        f.addParameter("cc", "MIDI CC 1|1").automatable = false;
        f.addParameter("wave", "Wave").steps = {"Sine", "Triangle", "Saw", "Square"};
        f.addParameter("on", "Limiter").steps = {"Off", "On"};
        f.addParameter("mode", "Mode").steps = {"Mono", "Stereo"};
        f.addParameter("numbers", "Numbers").steps = {"0", "1"};
        f.addParameter("wave", "Twice the same id");
        f.addParameter("", "No id");
        f.addParameter("odd", "").def = std::numeric_limits<float>::quiet_NaN();
        juce::StringArray many;
        for (int i = 0; i < 100; ++i) many.add(juce::String(i));
        f.addParameter("many", "Program").steps = many;
    });
    const auto& p = rig.device->params();
    REQUIRE(p.size() == 7);
    CHECK(p[0].id == "4711");
    CHECK(p[0].name == "Cutoff");
    CHECK(p[0].nameZh == "Cutoff");
    CHECK(p[0].unit == "Hz");
    CHECK(p[0].min == 0.0);
    CHECK(p[0].max == 1.0);
    CHECK(p[0].def == 0.25);
    CHECK_FALSE(p[0].isChoice());
    CHECK(rig.device->paramValue(0) == 0.75);
    CHECK(rig.device->paramIndex("wave") == 1);
    CHECK(rig.device->paramIndex("cc") == -1);

    // Values are 0..1 for every parameter. ParamSpec would round them with more than two choices.
    CHECK_FALSE(p[1].isChoice());
    CHECK(rig.device->paramSteps(1) == std::vector<std::string>{"Sine", "Triangle", "Saw", "Square"});
    CHECK(p[1].help == "Positions: 0 = Sine, 0.333 = Triangle, 0.667 = Saw, 1 = Square");
    CHECK(p[1].clamp(0.667) == 0.667);
    CHECK(p[2].isToggle());
    CHECK(p[2].choicesZh == std::vector<std::string>{"关", "开"});
    CHECK(p[3].choices == std::vector<std::string>{"Mono", "Stereo"});
    CHECK(p[4].isToggle());
    CHECK(p[5].name == "Parameter odd");
    CHECK(p[5].def == 0.0);
    CHECK(rig.device->paramSteps(6).empty());       // too many to list
    CHECK(rig.device->paramSteps(99).empty());

    rig.device->setParam(1, 0.3f);                  // snaps to the nearest position
    CHECK(rig.device->paramValue(1) == Approx(1.0 / 3.0));
    auto* wave = static_cast<FakeParameter*>(rig.fake->getParameters()[2]);
    CHECK(wave->value == Approx(1.0f / 3.0f));
    CHECK(wave->sets == 1);
    rig.device->setParam(1, 0.32f);                 // the same position: the plug-in is not bothered
    CHECK(wave->sets == 1);
    rig.device->setParam(1, 7.0f);
    CHECK(wave->value == 1.0f);
    rig.device->setParam(1, std::numeric_limits<float>::quiet_NaN());
    rig.device->setParam(-1, 0.5f);
    rig.device->setParam(7, 0.5f);
    CHECK(wave->value == 1.0f);
    CHECK(rig.device->paramValue(7) == 0.0);

    CHECK(rig.device->paramText(0, 0.5) == "510.0 Hz");
    CHECK(rig.device->paramText(1, 0.66) == "Saw");
    CHECK(rig.device->paramText(7, 0.5).empty());
}

TEST_CASE("texts typed by people find their value") {
    Rig rig(FakePlugin::stereoEffect(), [](FakePlugin& f) {
        f.addParameter("hz", "Cutoff").text = [](float v) { const float hz = 20.0f * std::pow(1000.0f, v); return hz >= 1000.0f ? juce::String(hz / 1000.0f, 2) + " kHz" : juce::String(hz, 1) + " Hz"; };
        auto& db = f.addParameter("db", "Gain");
        db.label = "dB";
        db.text = [](float v) { return v <= 0.0f ? juce::String("-inf") : juce::String(-60.0f + 72.0f * v, 1); };
        f.addParameter("time", "Release").text = [](float v) { const float ms = 1.0f + 4999.0f * v; return ms >= 1000.0f ? juce::String(ms / 1000.0f, 3) + " s" : juce::String(ms, 1) + " ms"; };
        f.addParameter("down", "Threshold").text = [](float v) { return juce::String(-60.0f * v, 2) + " dB"; };
        f.addParameter("wave", "Wave").steps = {"Sine", "Saw", "Pulse"};
        f.addParameter("sw", "Switch").steps = {"Off", "On"};
        f.addParameter("words", "Words").text = [](float v) { return v < 0.5f ? "soft" : "hard"; };
        f.addParameter("coarse", "Coarse").text = [](float v) { return juce::String(2.0f * v, 1); };
    });
    const auto find = [&](int i, const char* text) { return rig.device->paramFromText(i, text); };
    const auto shown = [&](int i, const char* text) { const auto v = rig.device->paramFromText(i, text); return v ? rig.device->paramText(i, *v) : std::string("none"); };
    CHECK(shown(0, "800 Hz") == "800.0 Hz");
    CHECK(shown(0, "1.2k") == "1.20 kHz");
    CHECK(shown(0, "1200") == "1.20 kHz");
    CHECK(*find(0, "1200") == Approx(std::log(60.0) / std::log(1000.0)).margin(0.001));
    CHECK(*find(0, "5") == 0.0);
    CHECK(*find(0, "99 kHz") == 1.0);
    CHECK_FALSE(find(0, "loud").has_value());
    CHECK_FALSE(find(0, "").has_value());
    CHECK(shown(1, "-6 dB") == "-6.0 dB");
    CHECK(*find(1, "-inf") == 0.0);
    CHECK(shown(2, "1.5 s") == "1.500 s");
    CHECK(shown(2, "1500 ms") == "1.500 s");
    CHECK(shown(2, "0.5 s") == "500.0 ms");
    CHECK(shown(3, "-12") == "-12.00 dB");
    CHECK(*find(4, "saw") == 0.5);
    CHECK(*find(5, "on") == 1.0);
    CHECK_FALSE(find(6, "12").has_value());
    CHECK(*find(7, "0.3") == Approx(0.15).margin(0.001));       // the middle of what is shown as 0.3
    CHECK(*find(7, "0") == 0.0);
    CHECK(*find(7, "2") == 1.0);
    CHECK_FALSE(find(70, "1").has_value());
}

TEST_CASE("changes in the plug-in's window are reported once, on the message thread") {
    Rig rig(FakePlugin::stereoEffect(), [](FakePlugin& f) { for (int i = 0; i < 20; ++i) f.addParameter("p" + juce::String(i), "P"); });
    std::vector<int> edits;
    const auto connection = rig.device->edited.connect([&](int i) {
        CHECK(juce::MessageManager::existsAndIsCurrentThread());
        edits.push_back(i);
    });
    const auto turn = [&](int i, float v) { static_cast<FakeParameter*>(rig.fake->getParameters()[i])->turn(v); };
    for (int i = 1; i <= 50; ++i) turn(3, static_cast<float>(i) / 50.0f);
    turn(5, 0.5f);
    CHECK(edits.empty());
    pump(120);
    CHECK(edits == std::vector<int>{3, 5});
    CHECK(rig.device->paramValue(3) == 1.0);

    edits.clear();
    rig.device->setParam(7, 0.25f);
    turn(7, 0.25f);                                     // the echo of what the host did
    std::thread([&] { turn(8, 0.6f); }).join();         // the plug-in itself, e.g. from its audio thread
    pump(120);
    CHECK(edits.empty());
    CHECK(rig.device->paramValue(8) == Approx(0.6));

    for (int i = 0; i < 20; ++i) turn(i, 0.9f);         // a preset
    pump(120);
    CHECK(edits == std::vector<int>{-1});

    pump(400);                                          // long enough after it was made
    edits.clear();
    rig.fake->updateHostDisplay(juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged(true));
    rig.fake->updateHostDisplay(juce::AudioProcessorListener::ChangeDetails().withProgramChanged(true));    // says so, but it is still the same
    pump(120);
    CHECK(edits == std::vector<int>{-1});
}

TEST_CASE("late answers do not undo what the host has set") {
    Rig rig(FakePlugin::stereoEffect(), [](FakePlugin& f) { f.addParameter("a", "A"); f.addParameter("b", "B"); });
    auto& slow = *static_cast<FakeParameter*>(rig.fake->getParameters()[0]);
    auto& rounding = *static_cast<FakeParameter*>(rig.fake->getParameters()[1]);
    int edits = 0;
    const auto connection = rig.device->edited.connect([&](int) { ++edits; });
    pump(500);      // long after it was made

    std::thread([&] { rig.device->setParam(0, 0.8f); }).join();
    slow.report(0.2f);                                  // true a moment ago
    CHECK(rig.device->paramValue(0) == Approx(0.8));
    pump(120);
    CHECK(rig.device->paramValue(0) == Approx(0.8));
    CHECK(slow.value == Approx(0.8f));                  // all agree again

    // One that rounds what it gets is not asked for ever, and the user has nothing to do with it.
    rounding.onSet = [&](float v) { rounding.report(std::round(v * 4.0f) / 4.0f); };
    rig.device->setParam(1, 0.3f);
    pump(700);
    CHECK(rounding.sets <= 2);
    CHECK(rounding.value == 0.25f);
    CHECK(rig.device->paramValue(1) == Approx(0.3));
    CHECK(edits == 0);

    // Out of the blue it can only have been the user, although this plug-in does not say that a knob is held.
    slow.report(0.4f);
    CHECK(pumpUntil([&] { return edits == 1; }));
    CHECK(rig.device->paramValue(0) == Approx(0.4));
}

TEST_CASE("the user's hand wins over automation") {
    Rig rig(FakePlugin::stereoEffect(), [](FakePlugin& f) { f.addParameter("a", "A"); });
    auto& knob = *static_cast<FakeParameter*>(rig.fake->getParameters()[0]);
    const auto automate = [&](float v) { std::thread([&] { rig.device->setParam(0, v); }).join(); };
    std::vector<std::pair<double, float>> edits;        // what the listener can see and what the plug-in has
    const auto connection = rig.device->edited.connect([&](int i) { edits.emplace_back(rig.device->paramValue(i), knob.value); });
    automate(0.1f);
    knob.turn(0.9f);
    automate(0.2f);     // the next block, before anybody could be told
    pump(120);
    REQUIRE(edits.size() == 1);
    CHECK(edits[0].first == Approx(0.9));
    CHECK(edits[0].second == Approx(0.9f));

    automate(0.3f);
    CHECK(rig.device->paramValue(0) == Approx(0.3));
    CHECK(knob.value == Approx(0.3f));
    pump(120);
    CHECK(edits.size() == 1);
}

TEST_CASE("a plug-in may take its time with a new state") {
    Rig rig(FakePlugin::stereoEffect(), [](FakePlugin& f) { f.addParameter("a", "A"); f.addParameter("b", "B"); });
    auto& a = *static_cast<FakeParameter*>(rig.fake->getParameters()[0]);
    auto& b = *static_cast<FakeParameter*>(rig.fake->getParameters()[1]);
    int edits = 0;
    const auto connection = rig.device->edited.connect([&](int) { ++edits; });
    pump(500);
    rig.device->setParam(0, 0.9f);
    b.turn(0.9f);
    rig.device->restoreState("Yml0AGxvZHk=");
    pumpUntil([] { return false; }, 60);        // not longer on slow machines: only what comes soon belongs to the state
    a.report(0.7f);     // now it is through with it
    b.report(0.6f);
    rig.fake->updateHostDisplay(juce::AudioProcessorListener::ChangeDetails().withNonParameterStateChanged(true));
    pump(120);
    CHECK(rig.device->paramValue(0) == Approx(0.7));
    CHECK(rig.device->paramValue(1) == Approx(0.6));
    CHECK(a.value == Approx(0.7f));
    CHECK(edits == 0);
    b.turn(0.5f);
    CHECK(pumpUntil([&] { return edits == 1; }));
}

TEST_CASE("latency is reported when it changes and kept within reason") {
    Rig rig(FakePlugin::stereoEffect(), [](FakePlugin& f) { f.setLatencySamples(100); });
    CHECK(rig.device->latency() == 100);
    int changes = 0;
    const auto connection = rig.device->latencyChanged.connect([&] { ++changes; });
    pump(80);
    CHECK(changes == 0);            // known since prepare()
    std::thread([&] { for (const int n : {200, 300, 400}) rig.fake->setLatencySamples(n); }).join();
    CHECK(rig.device->latency() == 400);
    CHECK(pumpUntil([&] { return changes > 0; }));
    CHECK(changes == 1);
    rig.fake->setLatencySamples(500);
    rig.fake->setLatencySamples(400);
    pump(80);
    CHECK(changes == 1);
    rig.fake->setLatencySamples(2'000'000'000);
    CHECK(rig.device->latency() == 480000);
    rig.fake->setLatencySamples(-5);
    CHECK(rig.device->latency() == 0);
}

TEST_CASE("tails are finite") {
    const auto tail = [](double reported) { return Rig(FakePlugin::stereoEffect(), [&](FakePlugin& f) { f.tail = reported; }).device->tailSeconds(); };
    CHECK(tail(1.5) == 1.5);
    CHECK(tail(std::numeric_limits<double>::infinity()) == 120.0);
    CHECK(tail(-1.0) == 0.0);
    CHECK(tail(std::numeric_limits<double>::quiet_NaN()) == 0.0);
}

TEST_CASE("state is standard base64 and bad input is ignored") {
    Rig rig(FakePlugin::stereoEffect(), [](FakePlugin& f) { f.state.append("bit\0lody", 8); });
    const auto saved = rig.device->captureState();
    CHECK(saved == "Yml0AGxvZHk=");
    rig.fake->state.reset();
    for (const char* bad : {"", "%%%", "====", "Yml0AGxvZHk"}) rig.device->restoreState(bad);
    CHECK(rig.fake->state.getSize() == 0);
    rig.device->restoreState(saved);
    CHECK(rig.device->captureState() == saved);
}

TEST_CASE("reset ends all notes and empties the plug-in") {
    juce::StringArray heard;
    Rig rig(FakePlugin::stereoSynth(), [&](FakePlugin& f) {
        f.instrument = f.midiIn = true;
        f.onProcess = [&](auto&, auto& midi) { for (const auto m : midi) heard.add(m.getMessage().getDescription().upToFirstOccurrenceOf(" Velocity", false, false)); };
    });
    Audio audio(256);
    play(*rig.device, audio, {noteOn(60, 1.0f), noteOn(64, 1.0f, 0, 0, 2)});
    heard.clear();
    const int before = rig.fake->resets;
    {
        const NoHeapScope guard;
        rig.device->reset();
        CHECK(guard.count() == 0);
    }
    CHECK(rig.fake->resets == before + 1);
    play(*rig.device, audio, {noteOn(72, 1.0f)});
    CHECK(heard.contains("Note off C3"));
    CHECK(heard.contains("Note off E3"));
    CHECK(heard[heard.size() - 1] == "Note on C4");     // the new note comes after the end of the old ones
    heard.clear();
    play(*rig.device, audio);
    CHECK(heard.isEmpty());
}

TEST_CASE("the plug-in's own bypass is used where it has one") {
    Rig without(FakePlugin::stereoEffect());
    CHECK_FALSE(without.device->setBypassed(true));
    Rig with(FakePlugin::stereoEffect(), [](FakePlugin& f) { f.bypass = &f.addParameter("bypass", "Bypass"); });
    Audio audio(256, 0.5f);
    CHECK(with.device->setBypassed(true));
    play(*with.device, audio);
    CHECK(with.fake->bypassedBlocks == 1);
    CHECK(with.fake->blocks == 0);
    CHECK(with.device->paramValue(0) == 1.0);
    CHECK(with.device->setBypassed(false));
    play(*with.device, audio);
    CHECK(with.fake->blocks == 1);
}

TEST_CASE("windows are told before the plug-in dies") {
    bool died = false, told = false;
    Rig rig(FakePlugin::stereoEffect(), [&](FakePlugin& f) { f.died = &died; });
    const auto connection = rig.device->closing.connect([&] { told = true; CHECK_FALSE(died); });
    rig.device.reset();
    CHECK(told);
    CHECK(died);
}

TEST_CASE("the plug-in sees the position of the song") {
    juce::AudioPlayHead::PositionInfo seen;
    Rig rig(FakePlugin::stereoEffect(), [&](FakePlugin& f) { f.onProcess = [&](auto&, auto&) { seen = *f.getPlayHead()->getPosition(); }; }, 48000, 480);
    ProcessInfo info;
    info.bpm = 90.0;
    info.beat = 6.0;
    info.playing = true;
    info.frames = 480;
    Audio audio(960);
    EventBuffer events;
    const auto process = [&] { rig.device->process(info, events, audio.left.data(), audio.right.data()); };
    process();
    CHECK(*seen.getBpm() == 90.0);
    CHECK(*seen.getPpqPosition() == 6.0);
    CHECK(*seen.getTimeInSamples() == 4 * 48000);
    CHECK(seen.getIsPlaying());
    CHECK_FALSE(seen.getTimeSignature().hasValue());        // better none than a wrong one
    CHECK_FALSE(seen.getLoopPoints().hasValue());

    // The tempo changes, the clock runs on; a block above the prepared size is split at the right beat.
    info.beat += 0.015;
    info.bpm = 180.0;
    info.frames = 960;
    process();
    CHECK(*seen.getTimeInSamples() == 4 * 48000 + 480 + 480);
    CHECK(*seen.getPpqPosition() == Approx(6.015 + 0.03));

    PluginTimeline timeline;
    timeline.meterNum = 7;
    timeline.meterDen = 8;
    timeline.barStart = 3.5;
    timeline.looping = true;
    timeline.loopStart = 3.5;
    timeline.loopEnd = 7.0;
    rig.device->setTimeline(timeline);
    info.beat = 3.5;                                        // jumped back
    info.frames = 480;
    process();
    CHECK(*seen.getTimeInSamples() == 56000);
    CHECK(seen.getTimeSignature()->numerator == 7);
    CHECK(seen.getTimeSignature()->denominator == 8);
    CHECK(*seen.getPpqPositionOfLastBarStart() == 3.5);
    CHECK(seen.getIsLooping());
    CHECK(seen.getLoopPoints()->ppqEnd == 7.0);
    CHECK_FALSE(seen.getIsRecording());

    info.playing = false;
    info.beat = -2.0;                                       // count-in
    process();
    process();
    CHECK(*seen.getTimeInSamples() == -32000);
    CHECK_FALSE(seen.getIsPlaying());
}

TEST_CASE("plug-ins that only change notes rewrite the events and leave the audio alone") {
    Rig rig(Buses(), [](FakePlugin& f) {
        f.midiIn = f.midiOut = true;
        f.onProcess = [](auto&, juce::MidiBuffer& midi) {
            juce::MidiBuffer out;
            for (const auto m : midi) {
                auto message = m.getMessage();
                if (message.isNoteOnOrOff()) message.setNoteNumber(message.getNoteNumber() + 12);
                out.addEvent(message, m.samplePosition + 5);
            }
            midi.swapWith(out);
        };
    });
    EventBuffer events;
    events.add(noteOn(60, 1.0f, 3, 9));
    events.add(noteOff(60, 299, 9));
    ProcessInfo info;
    info.frames = 300;
    Audio audio(300, 0.25f);
    rig.device->process(info, events, audio.left.data(), audio.right.data());
    REQUIRE(events.size() == 2);
    CHECK(events[0].pitch == 72);
    CHECK(events[0].frame == 8);
    CHECK(events[0].value == 1.0f);
    CHECK(events[1].type == Event::Type::noteOff);
    CHECK(events[1].frame == 299);                          // not outside of the block
    CHECK(audio.peak() == 0.25f);
}

TEST_CASE("offline rendering is announced") {
    Rig rig(FakePlugin::stereoEffect());
    CHECK_FALSE(rig.fake->isNonRealtime());
    const int before = rig.fake->prepares;
    rig.device->prepare(48000, 256);
    CHECK(rig.fake->prepares == before);                    // nothing has changed
    rig.device->setOffline(true);
    rig.device->prepare(48000, 256);
    CHECK(rig.fake->prepares == before + 1);
    CHECK(rig.fake->isNonRealtime());

    ProcessInfo info;                                       // whoever does not know setOffline() still gets it right
    info.offline = false;
    Audio audio(256);
    play(*rig.device, audio, {}, 256, info);
    CHECK_FALSE(rig.fake->isNonRealtime());
    info.offline = true;
    play(*rig.device, audio, {}, 256, info);
    CHECK(rig.fake->isNonRealtime());
}

TEST_CASE("a device that was never prepared is silent or transparent") {
    auto synth = std::make_unique<FakePlugin>(FakePlugin::stereoSynth());
    synth->instrument = true;
    const auto instrument = host::wrapPlugin(std::move(synth));
    Audio audio(100, 0.5f);
    play(*instrument, audio);
    CHECK(audio.peak() == 0.0f);
    const auto effect = host::wrapPlugin(std::make_unique<FakePlugin>(FakePlugin::stereoEffect()));
    audio = Audio(100, 0.5f);
    play(*effect, audio);
    effect->prepare(0.0, 256);
    effect->prepare(48000, 0);
    play(*effect, audio);
    effect->reset();
    CHECK(audio.peak() == 0.5f);
}
