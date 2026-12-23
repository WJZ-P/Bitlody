// Misbehaves while it is loaded. What it does depends on the name of its file, so that tests make copies
// under other names, or on the environment variable BITLODY_TEST_CRASH:
//
//   ...Crash    writes to address 0          ...Hang     never returns
//   ...Abort    calls abort()                ...Garbage  prints a lot of nonsense and ends the process
//   ...Throw    throws an exception          anything else: an ordinary effect that does nothing
#include <juce_audio_utils/juce_audio_utils.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <thread>

namespace {

void misbehave() {
    // The innermost folder or file that carries the name of the plug-in is the outermost ".vst3".
    juce::String mode = juce::SystemStats::getEnvironmentVariable("BITLODY_TEST_CRASH", {});
    if (mode.isEmpty())
        for (auto f = juce::File::getSpecialLocation(juce::File::currentExecutableFile); f != f.getParentDirectory(); f = f.getParentDirectory())
            if (f.hasFileExtension("vst3")) mode = f.getFileNameWithoutExtension();
    if (mode.endsWithIgnoreCase("Crash")) {
        volatile int* nowhere = nullptr;
        *nowhere = 1;
    } else if (mode.endsWithIgnoreCase("Abort")) {
        std::abort();
    } else if (mode.endsWithIgnoreCase("Hang")) {
        for (;;) std::this_thread::sleep_for(std::chrono::seconds(1));
    } else if (mode.endsWithIgnoreCase("Garbage")) {
        for (int i = 0; i < 3000; ++i) std::printf("{\"format\": \"VST3\", garbage %d \xff\xfe\n", i);     // more than a pipe holds
        std::fflush(stdout);
        std::exit(0);
    } else if (mode.endsWithIgnoreCase("Throw")) {
        throw std::runtime_error("licence not found");
    }
}

class Nothing final : public juce::AudioProcessor {
public:
    Nothing() : AudioProcessor(BusesProperties().withInput("Input", juce::AudioChannelSet::stereo(), true).withOutput("Output", juce::AudioChannelSet::stereo(), true)) { misbehave(); }
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    bool hasEditor() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    void prepareToPlay(double, int) override {}
    void releaseResources() override {}
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override {}
    void getStateInformation(juce::MemoryBlock&) override {}
    void setStateInformation(const void*, int) override {}
};

}  // namespace

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Nothing(); }
