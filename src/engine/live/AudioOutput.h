#pragma once
// The audio hardware. Opens what the user chose, or else the default output with low latency, and follows
// devices that come and go. Inputs are only open while they are needed, because the system shows people that
// a program is listening. Where there is no working output, a clock of its own keeps the song running
// silently. Message thread only.
#include "engine/live/Playback.h"

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_events/juce_events.h>

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace bitlody::engine {

class AudioOutput final : private juce::AudioIODeviceCallback, private juce::ChangeListener, private juce::AsyncUpdater {
public:
    // The audio is about to start with this format. Everything has to be prepared for it when this returns.
    using Starting = std::function<void(const Playback::Format&, const juce::AudioWorkgroup&)>;
    // settingsDir: where the choice of the user is kept; empty: nowhere.
    AudioOutput(Playback& playback, const juce::File& settingsDir, Starting starting);
    ~AudioOutput() override;

    // Opens the device and keeps an output running from now on.
    void open();
    juce::AudioDeviceManager& manager() noexcept { return manager_; }
    bool running() const noexcept { return ready_.load(std::memory_order_acquire); }       // a device asks for audio
    bool ticking() const noexcept { return running() || clock_ != nullptr; }                // time passes by itself
    std::string error() const;                          // in plain words, empty when the output works
    int dropouts() const;                               // as counted by the driver

    void needInputs(bool needed);
    int inputs() const noexcept { return running() ? inputCount_ : 0; }     // channels that are open
    std::string inputError() const { return inputError_; }
    // While this is set the device is not exchanged because of others that come or go.
    void hold(bool on);

private:
    class Manager final : public juce::AudioDeviceManager {
        void createAudioDeviceTypes(juce::OwnedArray<juce::AudioIODeviceType>& types) override;
    };
    class SilentClock;

    void audioDeviceIOCallbackWithContext(const float* const* in, int numIn, float* const* out, int numOut, int frames, const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart(juce::AudioIODevice* device) override;
    void audioDeviceStopped() override;
    void audioDeviceError(const juce::String& message) override;
    void changeListenerCallback(juce::ChangeBroadcaster*) override { settle(); }
    void handleAsyncUpdate() override { settle(); }

    void start(juce::AudioIODevice& device);
    void openWanted();
    juce::String look() const;
    void settle();
    void followDevices();
    void save();
    void later();

    Playback& playback_;
    const Starting starting_;
    const juce::File settingsFile_;
    Manager manager_;
    juce::String saved_;                                // contents of the settings file
    juce::String seen_;                                 // see look()
    juce::String openError_;
    std::string inputError_;
    bool enabled_ = false, held_ = false;
    std::unique_ptr<SilentClock> clock_;

    mutable std::mutex mutex_;                          // for the next one, which any thread may set
    juce::String deviceError_;
    std::atomic<bool> ready_{false}, waiting_{false};   // waiting: a device has started on another thread, and nothing is prepared yet

    // Used by the callback while ready_ is set.
    static constexpr int kMostInputs = 64;
    std::vector<int> inputMap_;                         // open channel -> channel of the hardware
    std::array<const float*, kMostInputs> inputs_{};
    int inputCount_ = 0;
    std::vector<float> left_, right_;                   // for channels that the device does not have
};

}  // namespace bitlody::engine
