// Gain with a sidechain. "Duck" lowers the gain by the momentary level of the sidechain, without any
// smoothing, so that tests can predict every sample:  out = in * gain * (1 - duck * |sidechain|)
#include <juce_audio_utils/juce_audio_utils.h>

#include <cmath>

namespace {

class Gain final : public juce::AudioProcessor {
public:
    Gain() : AudioProcessor(BusesProperties().withInput("Input", juce::AudioChannelSet::stereo(), true).withInput("Sidechain", juce::AudioChannelSet::stereo(), false).withOutput("Output", juce::AudioChannelSet::stereo(), true)) {
        addParameter(gain = new juce::AudioParameterFloat({"gain", 1}, "Gain", juce::NormalisableRange<float>(-60.0f, 12.0f), 0.0f, juce::AudioParameterFloatAttributes().withLabel("dB")));
        addParameter(duck = new juce::AudioParameterFloat({"duck", 1}, "Duck", juce::NormalisableRange<float>(0.0f, 100.0f), 0.0f, juce::AudioParameterFloatAttributes().withLabel("%")));
    }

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

    bool isBusesLayoutSupported(const BusesLayout& layout) const override {
        const auto usual = [](const juce::AudioChannelSet& s) { return s == juce::AudioChannelSet::stereo() || s == juce::AudioChannelSet::mono(); };
        const auto side = layout.getChannelSet(true, 1);
        return usual(layout.getMainOutputChannelSet()) && layout.getMainInputChannelSet() == layout.getMainOutputChannelSet() && (side.isDisabled() || usual(side));
    }

    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override {
        auto main = getBusBuffer(buffer, true, 0);
        const auto side = getBusBuffer(buffer, true, 1);
        const float g = juce::Decibels::decibelsToGain(gain->get()), amount = duck->get() * 0.01f;
        for (int c = 0; c < main.getNumChannels(); ++c)
            for (int i = 0; i < main.getNumSamples(); ++i) {
                const float s = side.getNumChannels() > 0 ? std::abs(side.getSample(juce::jmin(c, side.getNumChannels() - 1), i)) : 0.0f;
                main.setSample(c, i, main.getSample(c, i) * g * (1.0f - amount * s));
            }
    }

    void getStateInformation(juce::MemoryBlock& out) override {
        juce::MemoryOutputStream(out, false).writeFloat(gain->get());
    }
    void setStateInformation(const void* data, int size) override {
        if (size >= 4) *gain = juce::MemoryInputStream(data, static_cast<std::size_t>(size), false).readFloat();
    }

private:
    juce::AudioParameterFloat *gain = nullptr, *duck = nullptr;
};

}  // namespace

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Gain(); }
