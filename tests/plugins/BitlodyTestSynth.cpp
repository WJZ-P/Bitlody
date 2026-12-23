// A sine synth that does what the hosting tests ask it to. Besides the usual controls it has two for tests:
//
//   Probe    the output becomes a constant: what the host says about the song position (see Probe)
//   Action   behaves as if a user had done something in the plug-in's window, or misbehaves (see Action)
#include <juce_audio_utils/juce_audio_utils.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <memory>
#include <stdexcept>
#include <utility>

namespace {

enum class Probe { off, beat, tempo, playing, meter, barStart, loopEnd, seconds, offline };
enum class Action { none, turnLevel, loadPreset, changeState, growEditor, produceNan, throwException };
constexpr int kLatencies[] = {0, 64, 512};
constexpr float kProbeScale = 0.001f;

struct Voice {
    int pitch = -1;
    float velocity = 0.0f, envelope = 0.0f;
    bool down = false;
    double phase = 0.0;
};

class Synth final : public juce::AudioProcessor, private juce::AudioProcessorParameter::Listener, private juce::AsyncUpdater {
public:
    Synth() : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true).withOutput("Direct", juce::AudioChannelSet::stereo(), false)) {
        addParameter(level = new juce::AudioParameterFloat({"level", 1}, "Level", 0.0f, 1.0f, 0.5f));
        const auto hertz = juce::AudioParameterFloatAttributes().withLabel("Hz").withStringFromValueFunction([](float v, int) { return v >= 1000.0f ? juce::String(v / 1000.0f, 2) + " kHz" : juce::String(v, 1) + " Hz"; });
        auto tone = std::make_unique<juce::AudioProcessorParameterGroup>("tone", "Tone", "|");
        tone->addChild(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"wave", 1}, "Wave", juce::StringArray{"Sine", "Triangle", "Saw", "Square"}, 0));
        tone->addChild(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"tune", 1}, "Tune", juce::NormalisableRange<float>(-12.0f, 12.0f), 0.0f, juce::AudioParameterFloatAttributes().withLabel("st")));
        tone->addChild(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"cutoff", 1}, "Cutoff", juce::NormalisableRange<float>(20.0f, 20000.0f, 0.0f, 0.25f), 20000.0f, hertz));
        wave = static_cast<juce::AudioParameterChoice*>(tone->getParameters(false)[0]);
        tune = static_cast<juce::AudioParameterFloat*>(tone->getParameters(false)[1]);
        cutoff = static_cast<juce::AudioParameterFloat*>(tone->getParameters(false)[2]);
        addParameterGroup(std::move(tone));
        addParameter(hold = new juce::AudioParameterBool({"hold", 1}, "Hold", false));
        addParameter(width = new juce::AudioParameterChoice({"width", 1}, "Width", {"Mono", "Stereo"}, 1));
        addParameter(latency = new juce::AudioParameterChoice({"latency", 1}, "Latency", {"None", "64", "512"}, 0));
        addParameter(probe = new juce::AudioParameterChoice({"probe", 1}, "Probe", {"Off", "Beat", "Tempo", "Playing", "Meter", "Bar start", "Loop end", "Seconds", "Offline"}, 0));
        addParameter(action = new juce::AudioParameterChoice({"action", 1}, "Action", {"None", "Turn level", "Load preset", "Change state", "Grow editor", "Produce NaN", "Throw exception"}, 0));
        addParameter(new juce::AudioParameterFloat({"meter", 1}, "Meter", juce::NormalisableRange<float>(0.0f, 1.0f), 0.0f, juce::AudioParameterFloatAttributes().withAutomatable(false)));
        action->addListener(this);
        latency->addListener(this);
    }
    ~Synth() override {
        cancelPendingUpdate();
        action->removeListener(this);
        latency->removeListener(this);
    }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.25; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;

    bool isBusesLayoutSupported(const BusesLayout& layout) const override {
        const auto main = layout.getMainOutputChannelSet();
        return main == juce::AudioChannelSet::stereo() || main == juce::AudioChannelSet::mono();
    }

    void prepareToPlay(double sampleRate, int) override {
        rate = sampleRate;
        delay.fill(0.0f);
        reset();
        setLatencySamples(kLatencies[latency->getIndex()]);
    }
    void releaseResources() override {}
    void reset() override {
        voices.fill({});
        broken = false;
        lowpass = 0.0f;
    }

    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) override {
        const juce::ScopedNoDenormals noDenormals;
        if (throwNext.exchange(false)) throw std::runtime_error("asked for by the test");
        if (breakNext.exchange(false)) broken = true;
        const int channels = getMainBusNumOutputChannels();
        buffer.clear();
        auto next = midi.cbegin();
        const auto what = static_cast<Probe>(probe->getIndex());
        const float constant = what == Probe::off ? 0.0f : probeValue(what) * kProbeScale;
        const float k = 1.0f - std::exp(-juce::MathConstants<float>::twoPi * cutoff->get() / static_cast<float>(rate));
        for (int i = 0; i < buffer.getNumSamples(); ++i) {
            for (; next != midi.cend() && (*next).samplePosition <= i; ++next) handle((*next).getMessage());
            float x = what == Probe::off ? render() : constant;
            if (what == Probe::off && cutoff->get() < 19999.0f) x = lowpass += k * (x - lowpass);
            delay[static_cast<std::size_t>(written % static_cast<int>(delay.size()))] = x;
            x = delay[static_cast<std::size_t>((written - getLatencySamples() + static_cast<int>(delay.size())) % static_cast<int>(delay.size()))];
            written = (written + 1) % static_cast<int>(delay.size());
            if (broken) x = std::numeric_limits<float>::quiet_NaN();
            for (int c = 0; c < channels; ++c) buffer.setSample(c, i, x);
        }
        midi.clear();
    }

    void getStateInformation(juce::MemoryBlock& out) override {
        juce::XmlElement xml("state");
        xml.setAttribute("preset", preset);
        for (auto* p : getParameters()) xml.setAttribute(static_cast<juce::AudioProcessorParameterWithID*>(p)->paramID, static_cast<double>(p->getValue()));
        copyXmlToBinary(xml, out);
    }
    void setStateInformation(const void* data, int size) override {
        const auto xml = getXmlFromBinary(data, size);
        if (!xml) return;
        preset = xml->getStringAttribute("preset");
        for (auto* p : getParameters()) {
            const auto& id = static_cast<juce::AudioProcessorParameterWithID*>(p)->paramID;
            if (id != "action" && xml->hasAttribute(id)) p->setValueNotifyingHost(static_cast<float>(xml->getDoubleAttribute(id)));
        }
    }

    juce::AudioParameterFloat *level = nullptr, *tune = nullptr, *cutoff = nullptr;
    juce::AudioParameterBool* hold = nullptr;
    juce::AudioParameterChoice *wave = nullptr, *width = nullptr, *latency = nullptr, *probe = nullptr, *action = nullptr;
    juce::String preset = "Init";

private:
    float probeValue(Probe what) const {
        if (what == Probe::offline) return isNonRealtime() ? 1.0f : 0.0f;
        const auto position = getPlayHead() ? getPlayHead()->getPosition() : juce::nullopt;
        if (!position) return -1.0f;
        switch (what) {
            case Probe::beat: return static_cast<float>(position->getPpqPosition().orFallback(-1.0));
            case Probe::tempo: return static_cast<float>(position->getBpm().orFallback(-1.0));
            case Probe::playing: return position->getIsPlaying() ? 1.0f : 0.0f;
            case Probe::meter: { const auto m = position->getTimeSignature().orFallback(juce::AudioPlayHead::TimeSignature{0, 0}); return static_cast<float>(m.numerator * 100 + m.denominator); }
            case Probe::barStart: return static_cast<float>(position->getPpqPositionOfLastBarStart().orFallback(-1.0));
            case Probe::loopEnd: return position->getIsLooping() ? static_cast<float>(position->getLoopPoints().orFallback(juce::AudioPlayHead::LoopPoints{}).ppqEnd) : -1.0f;
            case Probe::seconds: return static_cast<float>(position->getTimeInSeconds().orFallback(static_cast<double>(position->getTimeInSamples().orFallback(0)) / rate));
            case Probe::off: case Probe::offline: break;
        }
        return -1.0f;
    }

    void handle(const juce::MidiMessage& m) {
        if (m.isNoteOn()) {
            for (auto& v : voices)
                if (v.envelope <= 0.0f && !v.down) {
                    v = {m.getNoteNumber(), m.getFloatVelocity(), 0.0f, true, 0.0};
                    break;
                }
        } else if (m.isNoteOff()) {
            for (auto& v : voices)
                if (v.down && v.pitch == m.getNoteNumber()) { v.down = false; break; }
        } else if (m.isPitchWheel()) {
            bend = static_cast<float>(m.getPitchWheelValue() - 8192) / 8192.0f * 2.0f;
        }
        // "All notes off" is ignored on purpose, as in many real plug-ins.
    }
    float render() {
        float sum = 0.0f;
        for (auto& v : voices) {
            const float target = v.down ? v.velocity : 0.0f;
            if (!v.down && v.envelope <= 0.0f) continue;
            v.envelope = v.envelope < target ? std::min(target, v.envelope + 0.02f) : std::max(target, v.envelope - 0.005f);
            v.phase += juce::MidiMessage::getMidiNoteInHertz(v.pitch) * std::exp2((tune->get() + bend) / 12.0) / rate;
            v.phase -= std::floor(v.phase);
            const auto t = static_cast<float>(v.phase);
            const float shapes[] = {std::sin(juce::MathConstants<float>::twoPi * t), 4.0f * std::abs(t - 0.5f) - 1.0f, 2.0f * t - 1.0f, t < 0.5f ? 1.0f : -1.0f};
            sum += shapes[wave->getIndex()] * v.envelope * level->get();
        }
        return sum;
    }

    void parameterValueChanged(int, float) override { triggerAsyncUpdate(); }
    void parameterGestureChanged(int, bool) override {}
    void handleAsyncUpdate() override;

    double rate = 44100.0;
    std::array<Voice, 16> voices{};
    std::array<float, 1024> delay{};
    int written = 0;
    float bend = 0.0f, lowpass = 0.0f;
    bool broken = false;
    std::atomic<bool> breakNext{false}, throwNext{false};
};

class Editor final : public juce::AudioProcessorEditor {
public:
    explicit Editor(Synth& s) : AudioProcessorEditor(s), slider(juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow), attachment(*s.level, slider) {
        addAndMakeVisible(slider);
        setResizable(true, false);
        setResizeLimits(200, 100, 800, 400);
        setSize(300, 150);
    }
    void paint(juce::Graphics& g) override { g.fillAll(juce::Colour(0xff333f48)); }
    void resized() override { slider.setBounds(getLocalBounds().reduced(10)); }

private:
    juce::Slider slider;
    juce::SliderParameterAttachment attachment;
};

juce::AudioProcessorEditor* Synth::createEditor() { return new Editor(*this); }

void Synth::handleAsyncUpdate() {
    if (const int now = kLatencies[latency->getIndex()]; now != getLatencySamples()) setLatencySamples(now);
    const auto turn = [](juce::AudioProcessorParameter& p, float value) {
        p.beginChangeGesture();
        p.setValueNotifyingHost(value);
        p.endChangeGesture();
    };
    switch (static_cast<Action>(action->getIndex())) {
        case Action::none: break;
        case Action::turnLevel: turn(*level, 0.75f); break;
        case Action::loadPreset:
            preset = "Loaded";
            for (auto* p : getParameters())
                if (p != action && p != probe && p != latency) turn(*p, p->getValue() < 0.5f ? 1.0f : 0.0f);
            break;
        case Action::changeState:
            preset = "Changed";
            updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
            break;
        case Action::growEditor:
            if (auto* e = getActiveEditor()) e->setSize(480, 240);
            break;
        case Action::produceNan: breakNext = true; break;
        case Action::throwException: throwNext = true; break;
    }
}

}  // namespace

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Synth(); }
