// Apple's own Audio Units, which every Mac has.
#include "Support.h"

#if JUCE_MAC

#include <AudioToolbox/AudioToolbox.h>

#include <thread>

using namespace bitlody;
using namespace bitlody::testing;
using Catch::Approx;

namespace {

std::unique_ptr<PluginProcessor> loadUnit(const char* identifier, double sampleRate = 48000, int maxFrames = 256) {
    juce::AudioUnitPluginFormat format;
    juce::OwnedArray<juce::PluginDescription> found;
    format.findAllTypesForFile(found, identifier);
    REQUIRE(found.size() == 1);
    juce::String error;
    auto instance = format.createInstanceFromDescription(*found[0], sampleRate, maxFrames, error);
    INFO(error);
    REQUIRE(instance);
    auto device = host::wrapPlugin(std::move(instance));
    device->prepare(sampleRate, maxFrames);
    return device;
}
constexpr const char* kSynth = "AudioUnit:Synths/aumu,dls ,appl";
constexpr const char* kDelay = "AudioUnit:Effects/aufx,dely,appl";
constexpr const char* kReverb = "AudioUnit:Effects/aufx,rvb2,appl";

// How much of a frequency there is.
double strength(const Audio& audio, double hertz, double sampleRate, int from) {
    double re = 0.0, im = 0.0;
    for (std::size_t i = static_cast<std::size_t>(from); i < audio.left.size(); ++i) {
        const double w = 2.0 * juce::MathConstants<double>::pi * hertz * static_cast<double>(i) / sampleRate;
        re += audio.left[i] * std::cos(w);
        im += audio.left[i] * std::sin(w);
    }
    return std::hypot(re, im) / static_cast<double>(audio.frames() - from);
}

}  // namespace

TEST_CASE("Apple's synthesizer plays the right note") {
    const auto synth = loadUnit(kSynth);
    synth->setParam(find(*synth, "Reverb Volume"), 0.0f);       // it rings on whatever one does
    Audio audio(48000);
    play(*synth, audio, {noteOn(69, 0.8f, 4800)});
    CHECK(audio.peak() > 0.01f);
    Audio start(4800);
    std::copy_n(audio.left.begin(), 4800, start.left.begin());
    CHECK(start.peak() < 1.0e-4f);
    const double a = strength(audio, 440.0, 48000, 9600);
    CHECK(a > 10.0 * strength(audio, 415.3, 48000, 9600));
    CHECK(a > 10.0 * strength(audio, 466.2, 48000, 9600));

    SECTION("reset stops it at once") {
        synth->reset();
        play(*synth, audio);
        CHECK(audio.peak(480) < 1.0e-5f);
    }
    SECTION("all notes off") {
        Event stop;
        stop.type = Event::Type::allNotesOff;
        Audio rest(96000);
        play(*synth, rest, {stop});
        CHECK(rest.peak(72000) < 0.05f * audio.peak());
    }
    SECTION("larger blocks than prepared") {
        Audio big(20000);
        play(*synth, big, {noteOn(60, 0.8f)}, 5000);
        CHECK(big.peak(10000) > 0.01f);
    }
}

TEST_CASE("Apple's delay is set in seconds and forgets its echoes on reset") {
    const auto delay = loadUnit(kDelay);
    CHECK(delay->params().size() == 4);
    const int time = find(*delay, "Delay Time"), feedback = find(*delay, "Feedback"), mix = find(*delay, "Dry/Wet Mix");
    CHECK(delay->params()[static_cast<std::size_t>(time)].id == "1");
    for (const auto& [index, text] : {std::pair<int, const char*>{time, "0.1"}, {feedback, "0"}, {mix, "100"}}) {
        const auto v = delay->paramFromText(index, text);
        REQUIRE(v.has_value());
        delay->setParam(index, static_cast<float>(*v));
    }
    Audio settle(48000);
    play(*delay, settle);       // it glides to the new time

    const auto impulse = [&] {
        Audio audio(9600);
        audio.left[0] = audio.right[0] = 0.5f;
        return audio;
    };
    auto audio = impulse();
    play(*delay, audio);
    const auto loudest = std::max_element(audio.left.begin(), audio.left.end(), [](float a, float b) { return std::abs(a) < std::abs(b); });
    CHECK(loudest - audio.left.begin() == Approx(4800).margin(48));
    CHECK(audio.peak() > 0.05f);

    audio = impulse();
    audio.left.resize(2400);
    audio.right.resize(2400);
    play(*delay, audio);
    delay->reset();
    Audio after(9600);
    play(*delay, after);
    CHECK(after.peak() < 1.0e-6f);
}

TEST_CASE("the time of Apple's delay may not be changed by the audio thread, so another does it") {
    const auto delay = loadUnit(kDelay);
    const int time = find(*delay, "Delay Time");
    const auto inPlugin = [&] { return delay->instance().getHostedParameter(1)->getValue(); };
    CHECK(delay->params()[static_cast<std::size_t>(time)].help.find("automation") != std::string::npos);
    REQUIRE(inPlugin() == Approx(0.5).margin(0.001));
    std::thread([&] { delay->setParam(time, 0.25f); }).join();
    CHECK(delay->paramValue(time) == Approx(0.25));
    CHECK(inPlugin() == Approx(0.5).margin(0.001));
    CHECK(pumpUntil([&] { return inPlugin() == Approx(0.25); }));

    // A song saved right after the change has it.
    std::thread([&] { delay->setParam(time, 0.75f); }).join();
    const auto saved = delay->captureState();
    const auto other = loadUnit(kDelay);
    other->restoreState(saved);
    CHECK(other->paramValue(time) == Approx(0.75).margin(0.001));

    // An export does not wait for anybody.
    delay->setOffline(true);
    delay->prepare(48000, 256);
    std::thread([&] { delay->setParam(time, 0.1f); }).join();
    CHECK(inPlugin() == Approx(0.1));
}

TEST_CASE("Apple's reverb rings, and its state can be saved") {
    const auto reverb = loadUnit(kReverb);
    const int mix = find(*reverb, "Dry/Wet Mix");
    // It declares 50 % and starts with half a percent.
    AudioUnitParameterValue real = -1.0f;
    AudioUnitGetParameter(reverb->instance().getAudioUnitClient()->getAudioUnitHandle(), 0, kAudioUnitScope_Global, 0, &real);
    CHECK(reverb->paramValue(mix) == Approx(real / 100.0).margin(1.0e-6));
    CHECK(pumpUntil([&] { return reverb->instance().getHostedParameter(0)->getValue() == Approx(real / 100.0); }));

    reverb->setParam(mix, 1.0f);
    Audio audio(24000);
    std::fill_n(audio.left.begin(), 480, 0.5f);
    std::fill_n(audio.right.begin(), 480, 0.5f);
    play(*reverb, audio);
    CHECK(audio.peak(12000) > 1.0e-4f);
    CHECK(reverb->tailSeconds() > 0.0);
    CHECK(reverb->tailSeconds() <= 120.0);

    int edits = 0;
    const auto connection = reverb->edited.connect([&](int) { ++edits; });
    reverb->setParam(mix, 0.25f);
    const auto saved = reverb->captureState();
    pump(100);
    CHECK(edits == 0);
    const auto other = loadUnit(kReverb);
    REQUIRE(other->paramValue(mix) != Approx(0.25));
    other->restoreState(saved);
    CHECK(other->paramValue(mix) == Approx(0.25).margin(0.001));
    for (std::size_t i = 0; i < reverb->params().size(); ++i) {
        CAPTURE(reverb->params()[i].name);
        CHECK_FALSE(reverb->params()[i].id.empty());
        CHECK_FALSE(reverb->paramText(static_cast<int>(i), 0.5).empty());
        CHECK(other->paramValue(static_cast<int>(i)) == Approx(reverb->paramValue(static_cast<int>(i))).margin(0.001));
    }
}

// Audio Units report their values a tenth of a second late, after loading all of them.
TEST_CASE("old reports of an Audio Unit do not undo what the host has set") {
    const auto reverb = loadUnit(kReverb);
    const int mix = find(*reverb, "Dry/Wet Mix");
    int edits = 0;
    const auto connection = reverb->edited.connect([&](int) { ++edits; });
    SECTION("made just now") {}
    SECTION("with a state from just now") {
        reverb->setParam(mix, 0.6f);
        const auto saved = reverb->captureState();
        pump(500);
        reverb->restoreState(saved);
        CHECK(reverb->paramValue(mix) == Approx(0.6));
    }
    std::thread([&] { reverb->setParam(mix, 0.3f); }).join();
    pump(600);
    CHECK(reverb->paramValue(mix) == Approx(0.3));
    CHECK(reverb->instance().getHostedParameter(0)->getValue() == Approx(0.3));     // a list of sliders shows this one
    AudioUnitParameterValue real = -1.0f;
    AudioUnitGetParameter(reverb->instance().getAudioUnitClient()->getAudioUnitHandle(), 0, kAudioUnitScope_Global, 0, &real);
    CHECK(real == Approx(30.0));
    CHECK(edits == 0);
}

TEST_CASE("process() of an Audio Unit does not allocate in our part once it is warm") {
    const auto delay = loadUnit(kDelay);
    std::vector<float> left(256, 0.1f), right(256, 0.1f);
    EventBuffer events;
    ProcessInfo info;
    info.frames = 256;
    for (int i = 0; i < 50; ++i) delay->process(info, events, left.data(), right.data());
    const NoHeapScope guard;
    for (int i = 0; i < 100; ++i) {
        delay->setParam(0, static_cast<float>(i) / 100.0f);
        delay->process(info, events, left.data(), right.data());
    }
    CHECK(guard.count() == 0);
}

#endif
