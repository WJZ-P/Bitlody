#pragma once
// Plug-ins that exist only in the tests. The tests decide when a plug-in is ready, and play the user in its
// window.
#include "TestDevices.h"
#include "host/PluginHost.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::testing {

// JUCE's side of it, which the engine only asks what kind of plug-in it is.
class FakeInstance final : public juce::AudioPluginInstance {
public:
    explicit FakeInstance(bool instrument) : instrument_(instrument) {}
    void fillInPluginDescription(juce::PluginDescription& d) const override { d.isInstrument = instrument_; }
    const juce::String getName() const override { return "Fake"; }
    void prepareToPlay(double, int) override {}
    void releaseResources() override {}
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override {}
    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override { return instrument_; }
    bool producesMidi() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override {}
    void setStateInformation(const void*, int) override {}

private:
    const bool instrument_;
};

// As an instrument it sounds all the time, as an effect it multiplies: both by "level". The state is the text
// "<level> <tone> <preset>".
class FakePlugin final : public PluginProcessor {
public:
    explicit FakePlugin(bool instrument) : instance_(instrument), instrument_(instrument) { ++alive; }
    ~FakePlugin() override { --alive; }

    void prepare(double sampleRate, int maxFrames) override { rate = sampleRate, frames = maxFrames; }
    void setParam(int index, float value) override {
        values_[static_cast<std::size_t>(index)] = value;
        ++paramsSet;
    }
    void reset() noexcept override {}
    void process(const ProcessInfo& info, EventBuffer&, float* l, float* r) noexcept override {
        longest = std::max(longest.load(), info.frames);
        offline = info.offline;
        const float level = values_[0];
        for (int i = 0; i < info.frames; ++i) {
            l[i] = instrument_ ? level : l[i] * level;
            r[i] = instrument_ ? level : r[i] * level;
        }
    }
    int latency() const noexcept override { return latency_; }

    juce::AudioPluginInstance& instance() noexcept override { return instance_; }
    const std::vector<ParamSpec>& params() const noexcept override {
        static const std::vector<ParamSpec> all = {ParamSpec::linear("level", "Level", "Level", 0, 1, 0.5), ParamSpec::linear("tone", "Tone", "Tone", 0, 1, 0.25)};
        return all;
    }
    int paramIndex(std::string_view id) const noexcept override { return id == "level" ? 0 : id == "tone" ? 1 : -1; }
    double paramValue(int index) const noexcept override { return values_[static_cast<std::size_t>(index)]; }
    std::string paramText(int index, double normal) const override { return std::to_string(index) + ":" + std::to_string(static_cast<int>(normal * 100.0)); }
    std::string captureState() const override { return std::to_string(values_[0]) + " " + std::to_string(values_[1]) + " " + preset; }
    void restoreState(const std::string& text) override {
        ++restored;
        const auto parts = juce::StringArray::fromTokens(juce::String(text), " ", "");
        values_[0] = parts[0].getFloatValue();
        values_[1] = parts[1].getFloatValue();
        preset = parts[2].toStdString();
        edited(-1);         // as many plug-ins do
    }
    void setTimeline(const PluginTimeline& t) noexcept override { timeline = t; }

    // ---- What the user does in the window of the plug-in.
    void turn(int index, double value) {
        values_[static_cast<std::size_t>(index)] = static_cast<float>(value);
        edited(index);
    }
    void choosePreset(const std::string& name, double level, double tone) {
        values_[0] = static_cast<float>(level);
        values_[1] = static_cast<float>(tone);
        preset = name;
        edited(-1);
    }
    void changeLatency(int newLatency) {
        latency_ = newLatency;
        latencyChanged();
    }

    std::string preset = "Init";
    double rate = 0.0;
    int frames = 0, restored = 0;
    std::atomic<int> paramsSet{0}, longest{0};
    std::atomic<bool> offline{false};
    PluginTimeline timeline;            // read it only while no audio runs
    static inline std::atomic<int> alive{0};

private:
    FakeInstance instance_;
    const bool instrument_;
    std::array<std::atomic<float>, 2> values_{0.5f, 0.25f};
    std::atomic<int> latency_{0};
};

// Stands in for PluginHost::create(). Plug-ins are called "synth" or "effect"; "missing" and "broken" cannot be had.
class FakePlugins {
public:
    using Done = std::function<void(Result<std::unique_ptr<PluginProcessor>>)>;
    std::function<void(const PluginRef&, double, int, Done)> factory() {
        return [this](const PluginRef& ref, double, int, Done done) {
            ++asked;
            pending_.push_back([this, name = ref.identifier, done = std::move(done)] {
                if (name == "missing" && !installed) return done(makeError("not_found", "The plug-in \"" + name + "\" is not installed."));
                if (name == "broken") return done(makeError("failed", "The plug-in could not be started."));
                auto plugin = std::make_unique<FakePlugin>(name != "effect");
                newest = plugin.get();
                ++created;
                done(std::unique_ptr<PluginProcessor>(std::move(plugin)));
            });
            if (!later) deliver();
        };
    }
    void deliver() {
        for (const auto& fn : std::exchange(pending_, {})) fn();
    }

    bool later = false;                 // plug-ins are only ready after deliver()
    bool installed = false;             // "missing" can be had after all
    int asked = 0, created = 0;
    FakePlugin* newest = nullptr;

private:
    std::vector<std::function<void()>> pending_;
};

inline DeviceId addPlugin(Project& p, TrackId track, const std::string& name, const std::string& state = {}, std::map<std::string, double> params = {}) {
    Device d;
    d.id = p.makeId<DeviceId>();
    d.type = "plugin";
    d.name = name;
    d.plugin.format = "VST3";
    d.plugin.identifier = name;
    d.plugin.name = name;
    d.pluginState = Cow<std::string>(state);
    d.params = std::move(params);
    p.editTrack(track)->devices.emplace_back(d);
    return d.id;
}

}  // namespace bitlody::testing
