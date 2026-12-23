#include "engine/live/AudioOutput.h"

#include <algorithm>
#include <utility>

namespace bitlody::engine {

namespace {

constexpr int kLowLatency = 256;            // frames asked for when the user has not chosen
constexpr double kClockRate = 48000.0;

double clockSeconds() noexcept { return juce::Time::getMillisecondCounterHiRes() * 0.001; }

std::string plain(const juce::String& message) { return message.replaceCharacters("\r\n", "  ").trim().trimCharactersAtEnd(".! ").toStdString(); }

int highestInput(const juce::AudioIODevice& device) { return device.getActiveInputChannels().getHighestBit() + 1; }

}  // namespace

// The low latency mode of Windows is as good as an ASIO driver on many machines and lets other programs play
// at the same time, so it comes first.
void AudioOutput::Manager::createAudioDeviceTypes(juce::OwnedArray<juce::AudioIODeviceType>& types) {
    juce::AudioDeviceManager::createAudioDeviceTypes(types);
    for (int i = 1; i < types.size(); ++i)
        if (types[i]->getTypeName() == "Windows Audio (Low Latency Mode)") types.move(i, 0);
}

// Stands in for a device: calls the engine as often as one would.
class AudioOutput::SilentClock final : public juce::Thread {
public:
    explicit SilentClock(Playback& playback) : Thread("Bitlody silent output"), playback_(playback), left_(kLowLatency), right_(kLowLatency) { startThread(); }
    ~SilentClock() override { stopThread(-1); }
    void run() override {
        double due = clockSeconds();
        while (!threadShouldExit()) {
            const double now = clockSeconds();
            if (now < due) {
                wait(std::max(1, static_cast<int>((due - now) * 1000.0)));
                continue;
            }
            playback_.process(nullptr, 0, left_.data(), right_.data(), kLowLatency, now);
            due = std::max(due, now - 0.1) + kLowLatency / kClockRate;      // after a sleep of the computer it does not hurry
        }
    }

private:
    Playback& playback_;
    std::vector<float> left_, right_;
};

AudioOutput::AudioOutput(Playback& playback, const juce::File& settingsDir, Starting starting)
    : playback_(playback), starting_(std::move(starting)), settingsFile_(settingsDir == juce::File() ? juce::File() : settingsDir.getChildFile("audio-device.xml")) {
    manager_.addAudioCallback(this);
    manager_.addChangeListener(this);
}

AudioOutput::~AudioOutput() {
    enabled_ = false;
    manager_.removeChangeListener(this);
    manager_.removeAudioCallback(this);
    manager_.closeAudioDevice();
    clock_.reset();
    cancelPendingUpdate();
}

// --------------------------------------------------------------------------------------- opening
void AudioOutput::open() {
    enabled_ = true;
    openWanted();
    seen_ = look();
    settle();
}

void AudioOutput::openWanted() {
    auto wanted = manager_.createStateXml();
    if (wanted == nullptr && settingsFile_.existsAsFile()) {
        saved_ = settingsFile_.loadFileAsString();
        wanted = juce::parseXML(saved_);
    }
    juce::AudioDeviceManager::AudioDeviceSetup preferred;
    preferred.bufferSize = kLowLatency;
    openError_ = manager_.initialise(0, 2, wanted.get(), true, {}, &preferred);
}

// Something has changed: a device was opened, closed, plugged in or pulled out, or the user chose another one.
void AudioOutput::settle() {
    if (waiting_.exchange(false))
        if (auto* device = manager_.getCurrentAudioDevice()) start(*device);
    followDevices();
    save();
    if (enabled_ && manager_.getCurrentAudioDevice() == nullptr && clock_ == nullptr) {
        Playback::Format format;
        format.sampleRate = kClockRate;
        format.blockFrames = kLowLatency;
        starting_(format, {});
        clock_ = std::make_unique<SilentClock>(playback_);
    }
}

// The outputs that exist, and which of them the system uses.
juce::String AudioOutput::look() const {
    const auto* type = manager_.getCurrentDeviceTypeObject();
    if (type == nullptr) return {};
    const auto names = type->getDeviceNames(false);
    return names.joinIntoString("\n") + "\n\n" + names[type->getDefaultDeviceIndex(false)];
}

void AudioOutput::followDevices() {
    const auto* type = manager_.getCurrentDeviceTypeObject();
    if (!enabled_ || held_ || type == nullptr) return;
    // Only when something is different, so that a device that cannot be opened is not tried for ever.
    const auto seen = look();
    if (std::exchange(seen_, seen) == seen) return;
    const auto names = type->getDeviceNames(false);
    const auto byDefault = names[type->getDefaultDeviceIndex(false)];

    const auto chosen = manager_.createStateXml();
    const auto wanted = chosen != nullptr ? chosen->getStringAttribute("audioOutputDeviceName") : byDefault;
    const auto current = manager_.getCurrentAudioDevice() != nullptr ? manager_.getAudioDeviceSetup().outputDeviceName : juce::String();
    if (wanted == current || !names.contains(wanted)) {
        if (current.isEmpty() && !names.isEmpty()) openWanted();
        return;
    }
    if (chosen != nullptr || current.isEmpty()) {
        openWanted();
        return;
    }
    auto setup = manager_.getAudioDeviceSetup();
    setup.outputDeviceName = wanted;
    setup.sampleRate = 0.0;
    setup.bufferSize = kLowLatency;
    openError_ = manager_.setAudioDeviceSetup(setup, false);
}

void AudioOutput::save() {
    if (settingsFile_ == juce::File()) return;
    const auto chosen = manager_.createStateXml();
    if (chosen == nullptr) return;
    const auto text = chosen->toString();
    if (text == saved_) return;
    saved_ = text;
    settingsFile_.getParentDirectory().createDirectory();
    settingsFile_.replaceWithText(text);
}

void AudioOutput::hold(bool on) {
    if (std::exchange(held_, on) && !on) settle();
}

std::string AudioOutput::error() const {
    const auto* device = manager_.getCurrentAudioDevice();
    juce::String reason = openError_;
    if (device != nullptr) {
        const std::lock_guard lock(mutex_);
        if (deviceError_.isEmpty()) return {};
        reason = deviceError_;
    }
    const auto* type = manager_.getCurrentDeviceTypeObject();
    if (device == nullptr && (type == nullptr || type->getDeviceNames(false).isEmpty())) return "There is no audio output. Connect headphones, speakers or an audio interface.";
    if (reason.isEmpty()) return "No audio output is open. Choose one in the audio settings.";
    return "The audio output does not work: " + plain(reason) + ". Another program may be using it. Close that program, or choose another output in the audio settings.";
}

int AudioOutput::dropouts() const {
    const auto* device = manager_.getCurrentAudioDevice();
    return device != nullptr ? std::max(0, device->getXRunCount()) : 0;
}

// ---------------------------------------------------------------------------------------- inputs
void AudioOutput::needInputs(bool needed) {
    const auto before = manager_.getAudioDeviceSetup();
    const bool open = manager_.getCurrentAudioDevice() != nullptr && before.inputDeviceName.isNotEmpty() && !before.inputChannels.isZero();
    if (needed) inputError_.clear();
    if (needed == open || (!enabled_ && manager_.getCurrentAudioDevice() == nullptr)) return;

    const auto chosen = manager_.createStateXml();
    const auto chosenInput = chosen != nullptr ? chosen->getStringAttribute("audioInputDeviceName") : juce::String();
    auto setup = before;
    setup.useDefaultInputChannels = false;
    setup.inputChannels.clear();
    if (needed) {
        const auto* type = manager_.getCurrentDeviceTypeObject();
        const auto names = type != nullptr ? type->getDeviceNames(true) : juce::StringArray();
        if (names.isEmpty()) {
            inputError_ = "There is no audio input. Connect a microphone or an audio interface.";
            return;
        }
        // Preferably the device that plays as well, because both directions then run at exactly the same speed.
        setup.inputDeviceName = names.contains(chosenInput) ? chosenInput : names.contains(before.outputDeviceName) ? before.outputDeviceName : names[std::max(0, type->getDefaultDeviceIndex(true))];
        setup.inputChannels.setRange(0, kMostInputs, true);
    } else {
        if (chosenInput.isNotEmpty()) return;           // the user wants it to be open
        setup.inputDeviceName.clear();
    }
    const auto error = manager_.setAudioDeviceSetup(setup, false);
    if (error.isEmpty()) return;
    if (needed) inputError_ = "The audio input \"" + setup.inputDeviceName.toStdString() + "\" cannot be opened: " + plain(error) + ".";
    openError_ = manager_.setAudioDeviceSetup(before, false);       // playback goes on without it
}

// --------------------------------------------------------------------------------- from the device
void AudioOutput::later() {
    if (juce::MessageManager::getInstanceWithoutCreating() != nullptr) triggerAsyncUpdate();
}

void AudioOutput::audioDeviceAboutToStart(juce::AudioIODevice* device) {
    ready_.store(false, std::memory_order_release);
    clock_.reset();
    {
        const std::lock_guard lock(mutex_);
        deviceError_.clear();
    }
    // Drivers restart themselves on threads of their own at times, but plug-ins must be prepared on this one.
    const auto* messages = juce::MessageManager::getInstanceWithoutCreating();
    if (messages == nullptr || messages->isThisTheMessageThread()) {
        start(*device);
    } else {
        waiting_ = true;
        later();
    }
}

void AudioOutput::start(juce::AudioIODevice& device) {
    waiting_ = false;
    const auto latency = [](int frames) { return std::clamp(frames, 0, 1 << 18); };
    Playback::Format format;
    format.sampleRate = device.getCurrentSampleRate();
    format.blockFrames = std::max(1, device.getCurrentBufferSizeSamples());
    format.inputLatency = latency(device.getInputLatencyInSamples());
    format.outputLatency = latency(device.getOutputLatencyInSamples());
    left_.assign(static_cast<std::size_t>(format.blockFrames), 0.0f);
    right_ = left_;
    inputs_.fill(nullptr);
    inputMap_.clear();
    const auto channels = device.getActiveInputChannels();
    for (int c = channels.findNextSetBit(0); c >= 0 && c < kMostInputs; c = channels.findNextSetBit(c + 1)) inputMap_.push_back(c);
    inputCount_ = std::min(kMostInputs, highestInput(device));
    starting_(format, device.getWorkgroup());
    ready_.store(true, std::memory_order_release);
}

void AudioOutput::audioDeviceStopped() {
    ready_.store(false, std::memory_order_release);
    later();
}

void AudioOutput::audioDeviceError(const juce::String& message) {
    {
        const std::lock_guard lock(mutex_);
        deviceError_ = message;
    }
    later();
}

void AudioOutput::audioDeviceIOCallbackWithContext(const float* const* in, int numIn, float* const* out, int numOut, int frames, const juce::AudioIODeviceCallbackContext&) {
    const double now = clockSeconds();
    const bool ready = running() && frames <= static_cast<int>(left_.size());       // JUCE makes sure of the second part
    for (int c = ready ? 2 : 0; c < numOut; ++c)
        if (out[c] != nullptr) clearAudio(out[c], frames);
    if (!ready) return;
    for (int c = 0; c < std::min(numIn, static_cast<int>(inputMap_.size())); ++c) inputs_[static_cast<std::size_t>(inputMap_[static_cast<std::size_t>(c)])] = in[c];
    float* left = numOut > 0 && out[0] != nullptr ? out[0] : left_.data();
    float* right = numOut > 1 && out[1] != nullptr ? out[1] : right_.data();
    playback_.process(inputs_.data(), inputCount_, left, right, frames, now);
    if (numOut == 1)
        for (int i = 0; i < frames; ++i) left[i] = 0.5f * (left[i] + right[i]);
}

}  // namespace bitlody::engine
