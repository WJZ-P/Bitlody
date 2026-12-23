#pragma once
// An audio driver without hardware. Nothing happens by itself: tests call FakeDriver::tick() where a real
// device would ask for the next block, and change the list of devices as if somebody pulled out a plug.
#include "GraphRig.h"

#include <juce_audio_devices/juce_audio_devices.h>

#include <algorithm>
#include <cstddef>
#include <deque>
#include <set>
#include <utility>
#include <vector>

namespace bitlody::testing {

class FakeDriver;

class FakeDevice final : public juce::AudioIODevice {
public:
    FakeDevice(FakeDriver& driver, const juce::String& output, const juce::String& input);
    ~FakeDevice() override;

    juce::StringArray getOutputChannelNames() override { return names(output, "Out "); }
    juce::StringArray getInputChannelNames() override { return names(input, "In "); }
    juce::Array<double> getAvailableSampleRates() override { return {44100.0, 48000.0, 96000.0}; }
    juce::Array<int> getAvailableBufferSizes() override { return {64, 128, 256, 512, 1024}; }
    int getDefaultBufferSize() override { return 512; }
    juce::String open(const juce::BigInteger& in, const juce::BigInteger& out, double sampleRate, int bufferSize) override;
    void close() override { stop(); }
    bool isOpen() override { return true; }
    void start(juce::AudioIODeviceCallback* newCallback) override {
        callback = newCallback;
        callback->audioDeviceAboutToStart(this);
    }
    void stop() override {
        if (auto* old = std::exchange(callback, nullptr)) old->audioDeviceStopped();
    }
    bool isPlaying() override { return callback != nullptr; }
    juce::String getLastError() override { return error; }
    int getCurrentBufferSizeSamples() override { return size; }
    double getCurrentSampleRate() override { return rate; }
    int getCurrentBitDepth() override { return 32; }
    juce::BigInteger getActiveOutputChannels() const override { return outputs; }
    juce::BigInteger getActiveInputChannels() const override { return inputs; }
    int getOutputLatencyInSamples() override;
    int getInputLatencyInSamples() override;

    const juce::String output, input;
    juce::AudioIODeviceCallback* callback = nullptr;
    juce::BigInteger outputs, inputs;
    juce::String error;
    double rate = 48000.0;
    int size = 512;

private:
    juce::StringArray names(const juce::String& device, const juce::String& prefix) const;
    FakeDriver& driver_;
};

class FakeDriver final : public juce::AudioIODeviceType {
public:
    FakeDriver() : AudioIODeviceType("Fake") {}
    void scanForDevices() override {}
    juce::StringArray getDeviceNames(bool wantInputs) const override { return wantInputs ? inputs : outputs; }
    int getDefaultDeviceIndex(bool forInput) const override { return forInput ? 0 : standard; }
    int getIndexOfDevice(juce::AudioIODevice* device, bool asInput) const override {
        const auto* fake = dynamic_cast<FakeDevice*>(device);
        return fake == nullptr ? -1 : asInput ? inputs.indexOf(fake->input) : outputs.indexOf(fake->output);
    }
    bool hasSeparateInputsAndOutputs() const override { return true; }
    juce::AudioIODevice* createDevice(const juce::String& output, const juce::String& input) override { return new FakeDevice(*this, output, input); }

    // A plug was pulled out or put in, or the system uses another output now.
    void changed() { callDeviceChangeListeners(); }

    // The next block. What the inputs hear is the output of some time ago, as if a cable connected them, or
    // `silence` when loopback is off.
    Stereo tick() {
        Stereo out;
        if (current == nullptr || current->callback == nullptr) return out;
        const auto n = static_cast<std::size_t>(current->size);
        const int outs = current->outputs.countNumberOfSetBits(), ins = current->inputs.countNumberOfSetBits();
        std::vector<std::vector<float>> in(static_cast<std::size_t>(ins), std::vector<float>(n, 0.0f)), played(static_cast<std::size_t>(outs), std::vector<float>(n, 9.0f));
        cable.resize(std::max(cable.size(), static_cast<std::size_t>(inputLatency + outputLatency)), {0.0f, 0.0f});
        const std::vector<std::pair<float, float>> arriving(cable.begin(), cable.begin() + static_cast<std::ptrdiff_t>(std::min(n, cable.size())));
        for (std::size_t i = 0; loopback && i < arriving.size(); ++i) {
            if (ins > 0) in[0][i] = arriving[i].first;
            if (ins > 1) in[1][i] = arriving[i].second;
        }
        std::vector<const float*> inPointers;
        std::vector<float*> outPointers;
        for (const auto& c : in) inPointers.push_back(c.data());
        for (auto& c : played) outPointers.push_back(c.data());
        current->callback->audioDeviceIOCallbackWithContext(inPointers.data(), ins, outPointers.data(), outs, current->size, {});
        out.l = played[0];
        out.r = outs > 1 ? played[1] : played[0];
        for (std::size_t i = 0; i < n; ++i) cable.push_back({out.l[i], out.r[i]});
        cable.erase(cable.begin(), cable.begin() + static_cast<std::ptrdiff_t>(n));
        return out;
    }
    Stereo run(int frames) {
        Stereo all;
        while (current != nullptr && static_cast<int>(all.size()) < frames) {
            const Stereo part = tick();
            if (part.size() == 0) break;
            all.l.insert(all.l.end(), part.l.begin(), part.l.end());
            all.r.insert(all.r.end(), part.r.begin(), part.r.end());
        }
        return all;
    }

    juce::StringArray outputs{"Speakers", "Headphones"}, inputs{"Microphone"};
    int standard = 0;                   // the output that the system uses
    int outputChannels = 2, inputChannels = 2;
    int outputLatency = 256, inputLatency = 256;        // at least one block together, or the cable would need the future
    std::set<juce::String> broken;      // devices that cannot be opened
    bool loopback = false;
    FakeDevice* current = nullptr;      // the one that is open
    int opened = 0;
    std::deque<std::pair<float, float>> cable;
};

inline FakeDevice::FakeDevice(FakeDriver& driver, const juce::String& out, const juce::String& in) : AudioIODevice(out.isNotEmpty() ? out : in, "Fake"), output(out), input(in), driver_(driver) {}
inline FakeDevice::~FakeDevice() {
    stop();
    if (driver_.current == this) driver_.current = nullptr;
}
inline juce::String FakeDevice::open(const juce::BigInteger& in, const juce::BigInteger& out, double sampleRate, int bufferSize) {
    stop();
    error.clear();
    for (const auto& name : {output, input})
        if (driver_.broken.count(name) > 0) error = "The device \"" + name + "\" is busy.";
    if (error.isNotEmpty()) return error;
    inputs = in;
    outputs = out;
    inputs.setRange(input.isEmpty() ? 0 : driver_.inputChannels, 1024, false);
    outputs.setRange(output.isEmpty() ? 0 : driver_.outputChannels, 1024, false);
    rate = sampleRate;
    size = bufferSize;
    driver_.current = this;
    ++driver_.opened;
    return {};
}
inline int FakeDevice::getOutputLatencyInSamples() { return driver_.outputLatency; }
inline int FakeDevice::getInputLatencyInSamples() { return driver_.inputLatency; }
inline juce::StringArray FakeDevice::names(const juce::String& device, const juce::String& prefix) const {
    juce::StringArray all;
    for (int i = 0; device.isNotEmpty() && i < (prefix == "In " ? driver_.inputChannels : driver_.outputChannels); ++i) all.add(prefix + juce::String(i + 1));
    return all;
}

}  // namespace bitlody::testing
