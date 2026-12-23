#include "host/PluginNative.h"

#include <cmath>
#include <utility>

#if JUCE_PLUGINHOST_VST3
#include <pluginterfaces/base/funknown.h>
#include <pluginterfaces/vst/ivstaudioprocessor.h>
#include <pluginterfaces/vst/ivstcomponent.h>
#endif

#if JUCE_MAC
#include <AudioToolbox/AudioToolbox.h>
#endif

namespace bitlody::host {

#if JUCE_MAC
namespace {

AudioUnit unitOf(const juce::AudioPluginInstance& instance) {
    const auto* client = instance.getAudioUnitClient();
    return client ? client->getAudioUnitHandle() : nullptr;
}

struct UnitParameter {
    AudioUnitParameterID id = 0;
    AudioUnitParameterInfo info{};
    bool valid = false;

    UnitParameter(AudioUnit unit, const juce::HostedAudioProcessorParameter& p) : id(static_cast<AudioUnitParameterID>(p.getParameterID().getLargeIntValue())) {
        UInt32 size = sizeof(info);
        valid = AudioUnitGetProperty(unit, kAudioUnitProperty_ParameterInfo, kAudioUnitScope_Global, id, &info, &size) == noErr;
        // The names in it belong to us, but are of no interest here.
        if (!valid) return;
        if ((info.flags & kAudioUnitParameterFlag_CFNameRelease) != 0 && info.cfNameString) CFRelease(info.cfNameString);
        if (info.unit == kAudioUnitParameterUnit_CustomUnit && info.unitName) CFRelease(info.unitName);
        info.cfNameString = info.unitName = nullptr;
    }
};

}  // namespace
#endif

PluginNative::PluginNative(juce::AudioPluginInstance& instance) : instance_(instance) {
   #if JUCE_PLUGINHOST_VST3
    if (const auto* client = instance.getVST3Client())
        if (auto* component = client->getIComponentPtr()) component->queryInterface(Steinberg::Vst::IAudioProcessor::iid, reinterpret_cast<void**>(&vst3_));
   #endif
}

PluginNative::~PluginNative() {
   #if JUCE_PLUGINHOST_VST3
    if (vst3_) vst3_->release();
   #endif
}

void PluginNative::flush() noexcept {
    try {
       #if JUCE_PLUGINHOST_VST3
        if (vst3_) {
            // The VST3 documentation names this very pair of calls for it, and allows it on this thread.
            vst3_->setProcessing(false);
            vst3_->setProcessing(true);
            return;
        }
       #endif
       #if JUCE_MAC
        if (const auto unit = unitOf(instance_)) {
            AudioUnitReset(unit, kAudioUnitScope_Global, 0);
            return;
        }
       #endif
        instance_.reset();
    } catch (...) {
        // A plug-in that cannot even do this will show it in process(), where it is dealt with.
    }
}

PluginNative::Access PluginNative::access(const juce::HostedAudioProcessorParameter& parameter) const {
    if (parameter.isAutomatable()) return Access::anyThread;
   #if JUCE_MAC
    if (const auto unit = unitOf(instance_)) {
        const UnitParameter p(unit, parameter);
        const bool isControl = p.valid && (p.info.flags & kAudioUnitParameterFlag_IsWritable) != 0 && (p.info.flags & kAudioUnitParameterFlag_MeterReadOnly) == 0;
        if (isControl && parameter.getName(64).trim().isNotEmpty()) return Access::messageThread;
    }
   #endif
    return Access::none;
}

LibraryHold::LibraryHold([[maybe_unused]] const juce::String& pluginFile) {
   #if JUCE_WINDOWS
    if (!juce::File::isAbsolutePath(pluginFile)) return;
    const juce::File plugin(pluginFile);
    juce::Array<juce::File> files;
    if (plugin.isDirectory())       // a bundle has one for each type of processor; the wrong ones do not open
        for (const auto& folder : plugin.getChildFile("Contents").findChildFiles(juce::File::findDirectories, false, "*-win")) files.addArray(folder.findChildFiles(juce::File::findFiles, false, "*.vst3"));
    else files.add(plugin);
    // Windows looks in the current folder for further libraries that a plug-in brings along. JUCE does the same.
    const auto before = juce::File::getCurrentWorkingDirectory();
    for (const auto& file : files) {
        file.getParentDirectory().setAsCurrentWorkingDirectory();
        juce::DynamicLibrary library;
        if (library.open(file.getFullPathName())) libraries_.push_back(std::move(library));
    }
    before.setAsCurrentWorkingDirectory();
   #endif
}

float PluginNative::value(const juce::HostedAudioProcessorParameter& parameter) const {
    const float known = parameter.getValue();
   #if JUCE_MAC
    if (const auto unit = unitOf(instance_)) {
        const UnitParameter p(unit, parameter);
        AudioUnitParameterValue real = 0.0f;
        if (!p.valid || !(p.info.maxValue > p.info.minValue) || AudioUnitGetParameter(unit, p.id, kAudioUnitScope_Global, 0, &real) != noErr) return known;
        const float normal = (real - p.info.minValue) / (p.info.maxValue - p.info.minValue);
        if (std::abs(normal - known) > 1.0e-6f) {
            AudioUnitEvent event{};
            event.mEventType = kAudioUnitEvent_ParameterValueChange;
            event.mArgument.mParameter = {unit, p.id, kAudioUnitScope_Global, 0};
            AUEventListenerNotify(nullptr, nullptr, &event);
        }
        return normal;
    }
   #endif
    return known;
}

}  // namespace bitlody::host
