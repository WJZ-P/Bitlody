#pragma once
// Helpers shared by the tests of the host module.
#include "host/PluginHost.h"
#include "host/PluginInstance.h"
#include "host/Text.h"
#include "support/NoAlloc.h"
#include "support/Patience.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#if JUCE_MAC
#include <pthread.h>
extern "C" {
using MallocLogger = void(std::uint32_t, std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uint32_t);
extern MallocLogger* malloc_logger;     // called by the system for every malloc, realloc and free
}
#endif

namespace bitlody::testing {

using host::fromJuce;
using host::toJuce;

// Like NoAllocScope, but strict: that one sees only operator new, while the buffers of JUCE call malloc
// themselves. Only macOS lets a program listen to malloc, and one platform is enough to find mistakes.
class NoHeapScope {
public:
    NoHeapScope() {
       #if JUCE_MAC
        calls = 0;
        watched = pthread_self();
        malloc_logger = [](std::uint32_t, std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uint32_t) {
            if (pthread_equal(pthread_self(), watched)) ++calls;
        };
       #endif
    }
    ~NoHeapScope() {
       #if JUCE_MAC
        malloc_logger = nullptr;
       #endif
    }
    int count() const noexcept { return calls + guard_.count(); }

private:
    static inline std::atomic<int> calls{0};
   #if JUCE_MAC
    static inline pthread_t watched{};      // not thread_local: the first use of one may call malloc
   #endif
    NoAllocScope guard_;
};

// Runs the message loop until the condition holds; false when it does not in time. The usual limit only matters
// when something is broken, so it is generous: test machines can be slow.
inline bool pumpUntil(const std::function<bool()>& done, int milliseconds = 90000) {
    const auto start = juce::Time::getMillisecondCounter();
    while (!done()) {
        if (juce::Time::getMillisecondCounter() - start > static_cast<juce::uint32>(milliseconds)) return false;
        juce::MessageManager::getInstance()->runDispatchLoopUntil(5);
    }
    return true;
}
inline void pump(int milliseconds) { pumpUntil([] { return false; }, static_cast<int>(milliseconds * bitlody::testing::slowness())); }

struct TempFolder {
    juce::File path = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("bitlody-test-" + juce::Uuid().toString());
    TempFolder() { path.createDirectory(); }
    ~TempFolder() { path.deleteRecursively(); }
};

inline juce::File thisProgram() { return juce::File::getSpecialLocation(juce::File::currentExecutableFile); }

inline Event noteOn(int pitch, float velocity, int frame = 0, std::uint32_t id = 0, int channel = 0) {
    return {Event::Type::noteOn, static_cast<std::uint8_t>(pitch), static_cast<std::uint8_t>(channel), frame, velocity, id};
}
inline Event noteOff(int pitch, int frame = 0, std::uint32_t id = 0, int channel = 0) {
    return {Event::Type::noteOff, static_cast<std::uint8_t>(pitch), static_cast<std::uint8_t>(channel), frame, 0.0f, id};
}

// A stereo signal and what is needed to push it through a device block by block.
struct Audio {
    std::vector<float> left, right;
    explicit Audio(int frames, float value = 0.0f) : left(static_cast<std::size_t>(frames), value), right(static_cast<std::size_t>(frames), value) {}
    int frames() const { return static_cast<int>(left.size()); }
    float peak(int from = 0) const {
        float p = 0.0f;
        for (std::size_t i = static_cast<std::size_t>(from); i < left.size(); ++i) p = std::max({p, std::abs(left[i]), std::abs(right[i])});
        return p;
    }
    // Frequency from the zero crossings of the left channel, accurate for simple waves.
    double hertz(double sampleRate, int from) const {
        double first = -1.0, last = -1.0;
        int count = 0;
        for (std::size_t i = static_cast<std::size_t>(from) + 1; i < left.size(); ++i)
            if (left[i - 1] < 0.0f && left[i] >= 0.0f) {
                last = static_cast<double>(i) - static_cast<double>(left[i] / (left[i] - left[i - 1]));
                if (first < 0.0) first = last;
                else ++count;
            }
        return count > 0 ? count * sampleRate / (last - first) : 0.0;
    }
};

// Processes the whole signal in blocks; events have frames relative to its start.
inline void play(DeviceProcessor& device, Audio& audio, std::vector<Event> events = {}, int block = 256, ProcessInfo info = {}) {
    EventBuffer buffer;
    for (int start = 0; start < audio.frames(); start += block) {
        buffer.clear();
        info.frames = std::min(block, audio.frames() - start);
        for (auto e : events)
            if (e.frame >= start && e.frame < start + info.frames) {
                e.frame -= start;
                buffer.add(e);
            }
        device.process(info, buffer, audio.left.data() + start, audio.right.data() + start);
        info.beat += info.frames * info.bpm / (60.0 * info.sampleRate);
    }
}

// Index of the parameter with this name.
inline int find(const PluginProcessor& p, const std::string& name) {
    for (std::size_t i = 0; i < p.params().size(); ++i)
        if (p.params()[i].name == name) return static_cast<int>(i);
    FAIL("no parameter " << name);
    return -1;
}

// ----------------------------------------------------------------------------------------- fake plug-in
class FakeParameter final : public juce::HostedAudioProcessorParameter {
public:
    juce::String id, name, label;
    float value = 0.0f, def = 0.0f;
    juce::StringArray steps;                                    // not empty: a stepped parameter with these texts
    std::function<juce::String(float)> text = [](float v) { return juce::String(v, 7); };
    bool automatable = true;
    int sets = 0;
    std::function<void(float)> onSet;

    // What the owner hears when the user turns the knob, and when the plug-in says "this is my value" by itself.
    void turn(float v) {
        beginChangeGesture();
        setValueNotifyingHost(v);
        endChangeGesture();
    }
    void report(float v) {
        value = v;
        sendValueChangedMessageToListeners(v);
    }

    float getValue() const override { return value; }
    void setValue(float v) override {
        value = v;
        ++sets;
        if (onSet) onSet(v);
    }
    float getDefaultValue() const override { return def; }
    juce::String getName(int) const override { return name; }
    juce::String getLabel() const override { return label; }
    juce::String getParameterID() const override { return id; }
    bool isAutomatable() const override { return automatable; }
    bool isDiscrete() const override { return !steps.isEmpty(); }
    int getNumSteps() const override { return steps.isEmpty() ? getDefaultNumParameterSteps() : steps.size(); }
    juce::String getText(float v, int) const override { return steps.isEmpty() ? text(v) : steps[juce::roundToInt(v * static_cast<float>(steps.size() - 1))]; }
    float getValueForText(const juce::String& t) const override { return t.getFloatValue(); }
};

// A plug-in inside the test program: everything can be looked at, and it does whatever the test wants.
class FakePlugin final : public juce::AudioPluginInstance {
public:
    using Set = juce::AudioChannelSet;
    using Buses = BusesProperties;      // protected in the base class
    explicit FakePlugin(const Buses& buses) : AudioPluginInstance(buses) {}
    static Buses stereoEffect() { return Buses().withInput("In", Set::stereo(), true).withOutput("Out", Set::stereo(), true); }
    static Buses stereoSynth() { return Buses().withOutput("Out", Set::stereo(), true); }

    FakeParameter& addParameter(juce::String id, juce::String name) {
        auto p = std::make_unique<FakeParameter>();
        p->id = std::move(id);
        p->name = std::move(name);
        auto& ref = *p;
        addHostedParameter(std::move(p));
        return ref;
    }

    bool instrument = false, midiIn = false, midiOut = false;
    std::function<void(juce::AudioBuffer<float>&, juce::MidiBuffer&)> onProcess;
    std::function<bool(const BusesLayout&)> supports = [](const BusesLayout&) { return true; };
    FakeParameter* bypass = nullptr;
    juce::MemoryBlock state;
    double tail = 0.0;
    int prepares = 0, releases = 0, resets = 0, bypassedBlocks = 0, blocks = 0;
    bool* died = nullptr;

    ~FakePlugin() override { if (died) *died = true; }

    void fillInPluginDescription(juce::PluginDescription& d) const override {
        d.name = "Fake";
        d.pluginFormatName = "Fake";
        d.isInstrument = instrument;
    }
    const juce::String getName() const override { return "Fake"; }
    void prepareToPlay(double, int) override { ++prepares; }
    void releaseResources() override { ++releases; }
    void reset() override { ++resets; }
    void processBlock(juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi) override {
        ++blocks;
        if (onProcess) onProcess(audio, midi);
    }
    void processBlockBypassed(juce::AudioBuffer<float>&, juce::MidiBuffer&) override { ++bypassedBlocks; }
    using AudioPluginInstance::processBlock;
    using AudioPluginInstance::processBlockBypassed;
    bool isBusesLayoutSupported(const BusesLayout& l) const override { return supports(l); }
    juce::AudioProcessorParameter* getBypassParameter() const override { return bypass; }
    double getTailLengthSeconds() const override { return tail; }
    bool acceptsMidi() const override { return midiIn; }
    bool producesMidi() const override { return midiOut; }
    std::function<juce::AudioProcessorEditor*()> makeEditor;
    juce::AudioProcessorEditor* createEditor() override { return makeEditor ? makeEditor() : nullptr; }
    bool hasEditor() const override { return makeEditor != nullptr; }
    int getNumPrograms() override { return 0; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock& out) override { out = state; }
    void setStateInformation(const void* data, int size) override { state.replaceAll(data, static_cast<std::size_t>(size)); }
};

// ----------------------------------------------------------------------------------------- real plug-ins
#ifdef BITLODY_TEST_SYNTH

// A host that knows the two test plug-ins.
struct Bench {
    std::unique_ptr<PluginHost> host = std::make_unique<PluginHost>(juce::File(), juce::File());

    Bench() {
        PluginHost::ScanOptions options;
        options.defaultFolders = false;
        options.formats = {"VST3"};
        host->setScanOptions(options);
        for (const char* plugin : {BITLODY_TEST_SYNTH, BITLODY_TEST_GAIN}) host->addSearchFolder(juce::File(plugin).getParentDirectory());
        host->scan();
        REQUIRE(pumpUntil([&] { return !host->scanStatus().running; }));
        REQUIRE(host->plugins().size() == 2);
    }
    std::unique_ptr<PluginProcessor> load(const char* name, double sampleRate = 48000, int maxFrames = 256) {
        PluginRef ref;
        ref.format = "VST3";
        ref.name = name;
        ref.vendor = "Bitlody Tests";
        std::unique_ptr<PluginProcessor> out;
        bool answered = false;
        host->create(ref, sampleRate, maxFrames, [&](auto r) {
            answered = true;
            if (r) out = std::move(*r);
            else FAIL_CHECK(r.error().message);
        });
        REQUIRE(pumpUntil([&] { return answered; }));
        REQUIRE(out);
        return out;
    }
};

inline void set(PluginProcessor& p, const std::string& name, double value) { p.setParam(find(p, name), static_cast<float>(value)); }
inline void choose(PluginProcessor& p, const std::string& name, const std::string& text) {
    const auto v = p.paramFromText(find(p, name), text);
    REQUIRE(v.has_value());
    p.setParam(find(p, name), static_cast<float>(*v));
}

// Lets audio run while the message loop does, as in the app: a VST3 plug-in hears of new values in process().
inline bool playUntil(PluginProcessor& p, const std::function<bool()>& done) {
    return pumpUntil([&] {
        Audio audio(256);
        play(p, audio);
        return done();
    });
}

#endif

}  // namespace bitlody::testing
