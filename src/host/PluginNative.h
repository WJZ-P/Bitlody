#pragma once
// What hosting needs and JUCE does not offer for every plug-in format, done with the format's own interface.
#include <juce_audio_processors/juce_audio_processors.h>

#include <vector>

namespace Steinberg::Vst { class IAudioProcessor; }

namespace bitlody::host {

class PluginNative {
public:
    explicit PluginNative(juce::AudioPluginInstance& instance);     // message thread; must die before the instance
    ~PluginNative();
    PluginNative(const PluginNative&) = delete;
    PluginNative& operator=(const PluginNative&) = delete;

    // Empties the delay lines, reverb tails and voices without touching the settings. Audio thread, between
    // two blocks of a prepared plug-in. AudioProcessor::reset() is not it: for VST3 it switches the plug-in off
    // and on again, which is forbidden on this thread, and for Audio Units it does nothing.
    void flush() noexcept;

    enum class Access {
        none,               // meters, hidden controls, and the 2000 parameters by which JUCE plug-ins receive MIDI controllers
        anyThread,
        messageThread       // Audio Units forbid the render thread to change some, e.g. the time of Apple's delay
    };
    Access access(const juce::HostedAudioProcessorParameter& parameter) const;

    // Normalised value of a parameter. JUCE believes that an Audio Unit starts with the defaults it declares,
    // and not all do; this asks the unit, and puts JUCE right as well. Message thread.
    float value(const juce::HostedAudioProcessorParameter& parameter) const;

private:
    juce::AudioPluginInstance& instance_;
    Steinberg::Vst::IAudioProcessor* vst3_ = nullptr;
};

// Keeps the library of a plug-in in memory while the plug-in is examined or started; to be created before the
// `try` around it. When that fails with an exception JUCE unloads the library on the way out, but on Windows
// the exception is part of the library: looking at it, or only forgetting it, would crash the program.
class LibraryHold {
public:
    explicit LibraryHold(const juce::String& pluginFile);       // does nothing for other identifiers, and on other systems

private:
    std::vector<juce::DynamicLibrary> libraries_;
};

}  // namespace bitlody::host
