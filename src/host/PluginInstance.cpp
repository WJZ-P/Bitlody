// visuals.values[0] = blocks muted so far because the plug-in failed or produced impossible samples
#include "host/PluginInstance.h"

#include "host/MidiEvents.h"
#include "host/PluginNative.h"
#include "host/Text.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bitlody::host {

namespace {

constexpr float kRunaway = 100.0f;          // +40 dB: a broken filter gets there, music does not
constexpr double kLongestTail = 120.0;      // seconds. "For ever" is a legal answer, but renders have to end
constexpr double kLongestLatency = 10.0;    // seconds
constexpr int kMostSteps = 64;              // parameters with more positions are treated as continuous
constexpr int kMostStepTexts = 4096;        // per plug-in: every text is a call into it
constexpr int kSingleEdits = 8;             // more parameters changing together: a preset was loaded
constexpr int kMostFailures = 8;            // exceptions in a row before the plug-in is left alone
constexpr int kTicksPerSecond = 30;
constexpr std::uint32_t kSettlingTicks = 10;    // the slowest answers of plug-ins take a third of that

// ------------------------------------------------------------------------------------------ position
class PlayHead final : public juce::AudioPlayHead {
public:
    juce::Optional<PositionInfo> getPosition() const override { return info_; }

    void update(const ProcessInfo& p, double sampleRate, double beat, int frames, const PluginTimeline* timeline) noexcept {
        const double bpm = p.bpm > 0.0 ? p.bpm : 120.0;
        // While the song runs on, samples are counted. The tempo of this moment only gives the position
        // after a jump: it says nothing about earlier tempo changes, and a drifting clock upsets plug-ins.
        const bool runsOn = p.playing && wasPlaying_ && std::abs(beat - expectedBeat_) < 0.01;
        samples_ = runsOn ? samples_ + lastFrames_ : static_cast<std::int64_t>(std::llround(beat * 60.0 / bpm * sampleRate));
        expectedBeat_ = beat + frames * bpm / (60.0 * sampleRate);
        lastFrames_ = frames;
        wasPlaying_ = p.playing;

        info_.setTimeInSamples(samples_);
        info_.setTimeInSeconds(static_cast<double>(samples_) / sampleRate);
        info_.setBpm(bpm);
        info_.setPpqPosition(beat);
        info_.setIsPlaying(p.playing);
        if (!timeline) return;
        info_.setIsRecording(timeline->recording);
        info_.setTimeSignature(TimeSignature{timeline->meterNum, timeline->meterDen});
        info_.setPpqPositionOfLastBarStart(timeline->barStart);
        info_.setIsLooping(timeline->looping);
        info_.setLoopPoints(LoopPoints{timeline->loopStart, timeline->loopEnd});
    }

private:
    PositionInfo info_;
    std::int64_t samples_ = 0;
    double expectedBeat_ = 0.0;
    int lastFrames_ = 0;
    bool wasPlaying_ = false;
};

// --------------------------------------------------------------------------------------------- texts
std::string shortNumber(double v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.3f", v);
    std::string s(buf);
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
    return s;
}

bool isPlainNumber(const juce::String& s) { return s.isNotEmpty() && s.containsOnly("0123456789.-") && s.containsAnyOf("0123456789"); }

// Plug-ins often answer "0.4999999" and leave the unit to the host.
juce::String tidy(juce::String text, const juce::String& unit) {
    text = text.trim();
    if (!isPlainNumber(text)) return text;
    if (text.fromFirstOccurrenceOf(".", false, false).length() > 2) {
        const double v = text.getDoubleValue();
        text = juce::String(v, std::abs(v) >= 1000.0 ? 0 : std::abs(v) >= 100.0 ? 1 : 2);
        if (text.containsOnly("-0.")) text = text.trimCharactersAtStart("-");      // no "-0.00"
    }
    return unit.isEmpty() ? text : text + (unit == "%" ? "" : " ") + unit;
}

// A number with its unit, as people and plug-ins write them.
struct Quantity {
    double value = 0.0;         // "1.2 kHz" = 1200
    double milliseconds = 0.0;  // the same for texts in "s" or "ms"
    bool isTime = false;
};

std::optional<Quantity> readQuantity(const juce::String& text) {
    const auto s = text.trim().toLowerCase();
    if (s.startsWith("-inf") || s.startsWith(juce::String::fromUTF8("-∞"))) return Quantity{-1.0e9, 0.0, false};
    const auto digits = s.initialSectionContainingOnly("+-0123456789.");
    if (!digits.containsAnyOf("0123456789")) return std::nullopt;
    const auto unit = s.substring(digits.length()).trim();
    Quantity q{digits.getDoubleValue(), 0.0, false};
    if (unit.startsWithChar('k')) q.value *= 1000.0;
    q.isTime = unit == "s" || unit == "ms" || unit == "sec";
    if (q.isTime) q.milliseconds = unit == "ms" ? q.value : q.value * 1000.0;
    return q;
}

// Folder names around each parameter, outermost first: "Osc 1 / Filter".
void collectGroups(const juce::AudioProcessorParameterGroup& group, const juce::String& path, std::map<const juce::AudioProcessorParameter*, juce::String>& out) {
    for (const auto* node : group) {
        if (const auto* p = node->getParameter()) out[p] = path;
        else if (const auto* sub = node->getGroup()) collectGroups(*sub, path.isEmpty() ? sub->getName().trim() : path + " / " + sub->getName().trim(), out);
    }
}

bool meansOffOn(const std::string& off, const std::string& on) {
    static constexpr std::pair<const char*, const char*> kPairs[] = {{"off", "on"}, {"no", "yes"}, {"false", "true"}, {"disabled", "enabled"}, {"0", "1"}};
    const auto a = toJuce(off), b = toJuce(on);
    if (a.isEmpty() || b.isEmpty() || a == b) return true;
    if (isPlainNumber(a) && isPlainNumber(b)) return true;
    return std::any_of(std::begin(kPairs), std::end(kPairs), [&](const auto& p) { return a.equalsIgnoreCase(p.first) && b.equalsIgnoreCase(p.second); });
}

// ------------------------------------------------------------------------------------------ instance
class PluginInstance final : public PluginProcessor, private juce::AudioProcessorListener, private juce::Timer {
public:
    explicit PluginInstance(std::unique_ptr<juce::AudioPluginInstance> instance) : instance_(std::move(instance)), native_(std::make_unique<PluginNative>(*instance_)) {
        juce::PluginDescription description;
        instance_->fillInPluginDescription(description);
        isInstrument_ = description.isInstrument;
        hasBypass_ = instance_->getBypassParameter() != nullptr;
        describeParameters();
        syncValues();
        program_ = currentProgram();
        instance_->setPlayHead(&playHead_);
        instance_->addListener(this);
        // Changes are reported through flags that this timer looks at: callbacks may come from the audio
        // thread, which must not post messages, and a turned knob should not cause hundreds of reports.
        startTimerHz(kTicksPerSecond);
    }

    ~PluginInstance() override {
        stopTimer();
        closing();
        instance_->removeListener(this);
        guarded([&] {
            instance_->setPlayHead(nullptr);
            instance_->releaseResources();
        });
        native_.reset();
        instance_.reset();
    }

    // ---- DeviceProcessor
    void prepare(double sampleRate, int maxFrames) override {
        const juce::SpinLock::ScopedLockType lock(guard_);
        const bool same = ready_ && sampleRate == sampleRate_ && maxFrames == maxFrames_ && offline_ == preparedOffline_ && wantsSidechain_ == hasSidechain_;
        if (same) native_->flush();        // doing it all over is slow in many plug-ins
        else configure(sampleRate, maxFrames);
        endNotesFirst_ = true;
        flushNext_ = false;
        failures_ = badRun_ = 0;
        reportedLatency_ = latency_;
    }

    // The engine passes the audio of another track when the state names one. The input is only switched on
    // then, because some plug-ins listen to it as soon as it exists, and would hear silence.
    void setState(const Json& state, const DeviceHost&) override {
        const auto it = state.is_object() ? state.find("sidechain") : state.end();
        wantsSidechain_ = it != state.end() && it->is_string() && !it->get_ref<const std::string&>().empty();
        if (juce::MessageManager::existsAndIsCurrentThread()) updateSidechain();     // otherwise the timer does it
    }

    void setParam(int index, float value) override {
        if (!valid(index) || !std::isfinite(value)) return;
        const auto& p = parameters_[static_cast<std::size_t>(index)];
        Live& live = live_[static_cast<std::size_t>(index)];
        value = std::clamp(value, 0.0f, 1.0f);
        if (p.steps > 1) value = std::round(value * static_cast<float>(p.steps - 1)) / static_cast<float>(p.steps - 1);
        live.setAt = ticks_.load();
        if (live.value.exchange(value) == value) return;
        // While rendering to a file this thread has time, and the value has to be there for the next block.
        if (!p.onMessageThread || nonRealtime_ || juce::MessageManager::existsAndIsCurrentThread()) p.source->setValue(value);
        else askToPassOn(live);
    }

    void reset() noexcept override {
        endNotesFirst_ = true;
        if (!guard_.tryEnter()) return;     // being prepared anew, which forgets everything as well
        if (ready_) native_->flush();
        guard_.exit();
    }

    void process(const ProcessInfo& info, EventBuffer& events, float* left, float* right) noexcept override {
        if (info.frames <= 0) return;
        const juce::ScopedNoDenormals noDenormals;
        if (info.offline) guard_.enter();
        else if (!guard_.tryEnter()) {
            // The message thread is changing the inputs. That takes a few blocks and happens once in a while.
            endNotesFirst_ = true;
            mute(left, right, info.frames);
            return;
        }
        if (ready_ && failures_ < kMostFailures) run(info, events, left, right);
        else if (isInstrument_ || ready_) mute(left, right, info.frames);
        guard_.exit();

        float peakL = 0.0f, peakR = 0.0f;
        for (int i = 0; i < info.frames; ++i) {
            peakL = std::max(peakL, std::abs(left[i]));
            peakR = std::max(peakR, std::abs(right[i]));
        }
        visuals.peakL.store(peakL, std::memory_order_relaxed);
        visuals.peakR.store(peakR, std::memory_order_relaxed);
        visuals.output.writeMono(left, right, info.frames);
    }

    int latency() const noexcept override { return latency_; }
    double tailSeconds() const noexcept override { return tail_; }

    // ---- PluginProcessor
    juce::AudioPluginInstance& instance() noexcept override { return *instance_; }
    const std::vector<ParamSpec>& params() const noexcept override { return specs_; }
    int paramIndex(std::string_view id) const noexcept override {
        const auto it = index_.find(id);
        return it != index_.end() ? it->second : -1;
    }
    double paramValue(int index) const noexcept override { return valid(index) ? static_cast<double>(live_[static_cast<std::size_t>(index)].value.load()) : 0.0; }
    const std::vector<std::string>& paramSteps(int index) const noexcept override {
        return valid(index) ? parameters_[static_cast<std::size_t>(index)].names : PluginProcessor::paramSteps(index);
    }

    std::string paramText(int index, double normal) const override {
        if (!valid(index)) return {};
        return fromJuce(textAt(index, std::clamp(std::isfinite(normal) ? normal : 0.0, 0.0, 1.0)));
    }

    std::optional<double> paramFromText(int index, const std::string& typed) const override {
        if (!valid(index)) return std::nullopt;
        const auto& p = parameters_[static_cast<std::size_t>(index)];
        const auto text = toJuce(typed).trim();
        for (std::size_t i = 0; i < p.names.size(); ++i)
            if (text.equalsIgnoreCase(toJuce(p.names[i]))) return static_cast<double>(i) / static_cast<double>(p.names.size() - 1);
        const auto& spec = specs_[static_cast<std::size_t>(index)];
        if (spec.isChoice())
            if (const auto choice = spec.parse(typed)) return choice;

        // The plug-in may be able to read it. JUCE falls back to the bare number, so check the answer.
        std::optional<double> own;
        guarded([&] { own = p.source->getValueForText(text); });
        if (own && *own >= 0.0 && *own <= 1.0 && textAt(index, *own).equalsIgnoreCase(text)) return own;

        // Otherwise look for the position whose text shows the wanted number.
        const auto wanted = readQuantity(text);
        if (!wanted) return std::nullopt;
        const auto distance = [&](double normal) -> std::optional<double> {
            const auto q = readQuantity(textAt(index, normal));
            if (!q) return std::nullopt;
            return wanted->isTime && q->isTime ? q->milliseconds - wanted->milliseconds : q->value - wanted->value;
        };
        const auto atZero = distance(0.0), atOne = distance(1.0);
        if (!atZero || !atOne || *atZero == *atOne) return std::nullopt;
        const double sign = *atOne > *atZero ? 1.0 : -1.0;
        if (*atZero * sign >= 0.0) return 0.0;      // beyond the range: the nearest end
        if (*atOne * sign <= 0.0) return 1.0;
        // Plug-ins show rounded numbers, so take the middle of the range that shows the wanted one.
        const double same = 1.0e-9 * std::max(1.0, std::abs(wanted->isTime ? wanted->milliseconds : wanted->value));
        const auto edge = [&](bool upper) -> std::optional<double> {
            double low = 0.0, high = 1.0;
            for (int i = 0; i < 32; ++i) {
                const double middle = 0.5 * (low + high);
                const auto d = distance(middle);
                if (!d) return std::nullopt;
                (*d * sign < (upper ? same : -same) ? low : high) = middle;
            }
            return high;
        };
        const auto from = edge(false), to = edge(true);
        if (!from || !to) return std::nullopt;
        return 0.5 * (*from + *to);
    }

    std::string captureState() const override {
        passOnWaiting();
        juce::MemoryBlock data;
        return guarded([&] { instance_->getStateInformation(data); }) ? fromJuce(juce::Base64::toBase64(data.getData(), data.getSize())) : std::string();
    }

    void restoreState(const std::string& base64) override {
        juce::MemoryOutputStream data;
        if (base64.empty() || !juce::Base64::convertFromBase64(data, toJuce(base64)) || data.getDataSize() == 0) return;
        passOnWaiting();
        for (std::size_t i = 0; i < parameters_.size(); ++i) {      // whatever was going on, the state replaces it
            live_[i].setAt = longAgo();
            live_[i].held = false;
            live_[i].touched = false;
        }
        restoring_ = true;
        guarded([&] { instance_->setStateInformation(data.getData(), static_cast<int>(data.getDataSize())); });
        settlingSince_ = ticks_.load();
        restoring_ = false;
        syncValues();
        program_ = currentProgram();
        updateTail();
    }

    void setOffline(bool offline) override { offline_ = offline; }
    void setTimeline(const PluginTimeline& timeline) noexcept override {
        timeline_ = timeline;
        hasTimeline_ = true;
    }
    bool setBypassed(bool bypassed) noexcept override {
        if (!hasBypass_) return false;
        if (bypassed_ == bypassed) return true;
        bypassed_ = bypassed;
        if (bypassIndex_ >= 0) {
            Live& live = live_[static_cast<std::size_t>(bypassIndex_)];
            live.setAt = ticks_.load();
            live.value = bypassed ? 1.0f : 0.0f;        // JUCE moves it in the next block
        }
        return true;
    }

private:
    struct Parameter {
        juce::HostedAudioProcessorParameter* source = nullptr;
        int steps = 0;                      // number of positions, 0 = continuous
        std::vector<std::string> names;     // of the positions
        bool onMessageThread = false;       // may only be set there
    };
    // What happens to it while the plug-in runs. Times are counted in ticks of the timer, because late answers
    // come through the same event loop and are delayed with it.
    struct Live {
        std::atomic<float> value{0.0f};                 // last known, whoever changed it
        std::atomic<std::uint32_t> setAt{longAgo()};    // by the host
        std::atomic<bool> waiting{false};               // the message thread has to hand the value over
        std::atomic<bool> held{false};                  // the user has the knob in hand, in the plug-in's window
        // Message thread
        bool touched = false;                           // changed by the user, not yet reported
        float byHand = 0.0f;                            // to this value
        std::uint32_t repeatedFor = longAgo();          // the setAt for which the value was sent once more
    };
    struct Bus { int channel = 0, channels = 0; };      // where its audio is in io_; 0 channels = switched off

    // Calls into the plug-in from the message thread. An exception must not reach the event loop.
    template <class Fn>
    static bool guarded(Fn&& fn) noexcept {
        try {
            fn();
            return true;
        } catch (...) {
            return false;
        }
    }
    bool valid(int index) const noexcept { return index >= 0 && index < static_cast<int>(parameters_.size()); }
    static constexpr std::uint32_t longAgo() noexcept { return 0u - kSettlingTicks; }       // the ticks start at 0
    bool justNow(std::uint32_t tick) const noexcept { return ticks_ - tick < kSettlingTicks; }

    // ------------------------------------------------------------------------------------ parameters
    void describeParameters() {
        std::map<const juce::AudioProcessorParameter*, juce::String> groups;
        collectGroups(instance_->getParameterTree(), {}, groups);
        const auto& all = instance_->getParameters();
        fromSource_.assign(static_cast<std::size_t>(all.size()), -1);
        int texts = 0;
        for (int i = 0; i < all.size(); ++i) {
            auto* source = instance_->getHostedParameter(i);
            const auto access = native_->access(*source);
            if (access == PluginNative::Access::none) continue;
            Parameter p;
            p.source = source;
            p.onMessageThread = access == PluginNative::Access::messageThread;
            ParamSpec spec;
            spec.id = fromJuce(source->getParameterID());
            if (spec.id.empty() || index_.count(spec.id) > 0) continue;
            spec.group = spec.groupZh = fromJuce(groups[source]);
            const double def = source->getDefaultValue();
            spec.def = std::isfinite(def) ? std::clamp(def, 0.0, 1.0) : 0.0;
            const int steps = source->isBoolean() ? 2 : source->isDiscrete() ? source->getNumSteps() : 0;
            p.steps = steps >= 2 && steps <= kMostSteps ? steps : 0;
            if (texts + p.steps <= kMostStepTexts) {
                texts += p.steps;
                for (int k = 0; k < p.steps; ++k)
                    p.names.push_back(fromJuce(source->getText(static_cast<float>(k) / static_cast<float>(p.steps - 1), 64).trim()));
                if (std::all_of(p.names.begin(), p.names.end(), [&](const auto& n) { return n == p.names.front(); })) p.names.clear();
            }
            if (p.steps == 2) {
                spec.def = std::round(spec.def);
                const bool plain = p.names.empty() || meansOffOn(p.names[0], p.names[1]);
                spec.choices = plain ? std::vector<std::string>{"off", "on"} : p.names;
                if (plain) spec.choicesZh = {"关", "开"};
            } else if (!p.names.empty() && p.names.size() <= 24) {
                // Tells an AI which numbers to use, see paramSteps().
                spec.help = "Positions:";
                for (std::size_t k = 0; k < p.names.size(); ++k)
                    spec.help += (k == 0 ? " " : ", ") + shortNumber(static_cast<double>(k) / static_cast<double>(p.names.size() - 1)) + " = " + p.names[k];
            }
            if (p.onMessageThread) spec.help += std::string(spec.help.empty() ? "" : ". ") + "Changes in steps of 30 ms while playing, so it is not for fast automation.";
            const int index = static_cast<int>(parameters_.size());
            if (source == instance_->getBypassParameter()) bypassIndex_ = index;
            fromSource_[static_cast<std::size_t>(i)] = index;
            index_[spec.id] = index;
            parameters_.push_back(std::move(p));
            specs_.push_back(std::move(spec));
        }
        updateNames();
        live_ = std::make_unique<Live[]>(parameters_.size());
    }

    void updateNames() {
        for (std::size_t i = 0; i < parameters_.size(); ++i) {
            auto& spec = specs_[i];
            spec.name = fromJuce(parameters_[i].source->getName(64).trim());
            if (spec.name.empty()) spec.name = "Parameter " + spec.id;
            spec.nameZh = spec.name;
            spec.unit = fromJuce(parameters_[i].source->getLabel().trim());
        }
    }

    void syncValues() {
        for (std::size_t i = 0; i < parameters_.size(); ++i) {
            float v = 0.0f;
            guarded([&] { v = native_->value(*parameters_[i].source); });
            live_[i].value = std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : 0.0f;
        }
    }

    void askToPassOn(Live& live) const noexcept {
        live.waiting = true;
        anyWaiting_ = true;
    }

    void passOn(std::size_t i) const {
        const float value = live_[i].value;
        guarded([&] { parameters_[i].source->setValue(value); });
        if (live_[i].value != value) askToPassOn(live_[i]);     // this may have overtaken a newer one from the audio thread
    }

    void passOnWaiting() const {
        if (!anyWaiting_.exchange(false)) return;
        for (std::size_t i = 0; i < parameters_.size(); ++i)
            if (live_[i].waiting.exchange(false)) passOn(i);
    }

    juce::String textAt(int index, double normal) const {
        const auto i = static_cast<std::size_t>(index);
        juce::String text;
        guarded([&] { text = parameters_[i].source->getText(static_cast<float>(normal), 128); });
        text = tidy(text, toJuce(specs_[i].unit));
        return text.isNotEmpty() ? text : juce::String(normal, 2);
    }

    // ---------------------------------------------------------------------- what the plug-in tells us
    int ours(int source) const noexcept { return source >= 0 && source < static_cast<int>(fromSource_.size()) ? fromSource_[static_cast<std::size_t>(source)] : -1; }

    // On the message thread this is the user's hand in the plug-in's window, with two exceptions:
    // - An echo of what the host has set. It may be old: Audio Units answer after 100 ms, and VST3 plug-ins that
    //   announce new values read them from their window, which lags behind automation. The host's value stays.
    // - A plug-in that is still busy with its new state, or was just made or prepared: taken over in silence.
    void audioProcessorParameterChanged(juce::AudioProcessor*, int source, float value) override {      // any thread
        const int index = ours(source);
        if (index < 0 || !std::isfinite(value)) return;
        Live& live = live_[static_cast<std::size_t>(index)];
        if (!juce::MessageManager::existsAndIsCurrentThread()) {
            live.value = value;         // what the plug-in does by itself while it plays
            return;
        }
        if (std::abs(live.value - value) < 1.0e-6f) return;
        const std::uint32_t setAt = live.setAt;
        if (!live.held && justNow(setAt)) {
            // Sent once more, so that the plug-in, its window and JUCE agree. Not again and again: some round it.
            if (std::exchange(live.repeatedFor, setAt) != setAt) askToPassOn(live);
            return;
        }
        live.value = value;
        if (!live.held && settling()) return;
        live.byHand = value;
        live.touched = anyTouched_ = true;
    }

    void audioProcessorParameterChangeGestureBegin(juce::AudioProcessor*, int source) override { hold(source, true); }
    void audioProcessorParameterChangeGestureEnd(juce::AudioProcessor*, int source) override { hold(source, false); }
    void hold(int source, bool on) noexcept {
        if (const int index = ours(source); index >= 0) live_[static_cast<std::size_t>(index)].held = on;
    }
    bool settling() const noexcept { return restoring_ || justNow(settlingSince_); }

    void audioProcessorChanged(juce::AudioProcessor*, const ChangeDetails& details) override {          // any thread
        if (details.latencyChanged) {
            readLatency();
            latencyDirty_ = true;
        }
        if (details.parameterInfoChanged) namesDirty_ = true;
        if (details.programChanged) programDirty_ = true;
        if (details.nonParameterStateChanged && !settling()) stateDirty_ = true;
    }

    void timerCallback() override {
        ++ticks_;
        passOnWaiting();
        updateSidechain();
        if (namesDirty_.exchange(false)) guarded([&] { updateNames(); });
        if (latencyDirty_.exchange(false) && reportedLatency_ != latency_) {
            reportedLatency_ = latency_;
            latencyChanged();
        }

        // VST3 plug-ins say "the program changed" on every occasion, so see whether it did.
        bool other = stateDirty_.exchange(false);
        if (programDirty_.exchange(false)) {
            auto now = currentProgram();
            other |= now != program_ && !settling();
            program_ = std::move(now);
        }
        std::vector<int> changed;
        if (std::exchange(anyTouched_, false))
            for (std::size_t i = 0; i < parameters_.size(); ++i)
                if (std::exchange(live_[i].touched, false)) changed.push_back(static_cast<int>(i));
        if (!other && changed.empty()) return;
        updateTail();
        const bool everything = other || changed.size() > static_cast<std::size_t>(kSingleEdits);
        for (const int index : changed) {
            // Automation may have moved it on since. The hand wins, and paramValue() has to say what it did.
            Live& live = live_[static_cast<std::size_t>(index)];
            if (justNow(live.setAt) && live.value.exchange(live.byHand) != live.byHand) passOn(static_cast<std::size_t>(index));
            if (!everything) edited(index);
        }
        if (everything) edited(-1);
    }

    std::pair<int, juce::String> currentProgram() const {
        std::pair<int, juce::String> out{0, {}};
        guarded([&] {
            if (instance_->getNumPrograms() <= 0) return;
            out.first = instance_->getCurrentProgram();
            out.second = instance_->getProgramName(out.first);
        });
        return out;
    }

    void readLatency() noexcept {
        const double most = kLongestLatency * std::max(1.0, sampleRate_.load());
        latency_ = std::clamp(instance_->getLatencySamples(), 0, static_cast<int>(most));
    }

    void updateTail() {
        double tail = 0.0;
        guarded([&] { tail = instance_->getTailLengthSeconds(); });
        tail_ = tail > 0.0 ? std::min(tail, kLongestTail) : 0.0;     // not a number counts as none
    }

    // ------------------------------------------------------------------------------- inputs and outputs
    void updateSidechain() {
        if (!ready_ || wantsSidechain_ == hasSidechain_) return;
        const juce::SpinLock::ScopedLockType lock(guard_);
        configure(sampleRate_, maxFrames_);
    }

    // Message thread, with the guard held.
    void configure(double sampleRate, int maxFrames) {
        ready_ = false;
        sampleRate_ = sampleRate;
        maxFrames_ = maxFrames;
        preparedOffline_ = offline_;
        nonRealtime_ = offline_;
        hasSidechain_ = wantsSidechain_;
        if (!(sampleRate > 0.0) || maxFrames <= 0) return;
        settlingSince_ = ticks_.load();
        ready_ = guarded([&] {
            instance_->releaseResources();
            chooseLayout(hasSidechain_);
            instance_->setNonRealtime(offline_);
            instance_->setRateAndBufferSizeDetails(sampleRate, maxFrames);
            instance_->prepareToPlay(sampleRate, maxFrames);
        });
        readBuses();
        io_.setSize(std::max({1, instance_->getTotalNumInputChannels(), instance_->getTotalNumOutputChannels()}), maxFrames);
        readLatency();
        updateTail();
    }

    // Stereo wherever the plug-in agrees; otherwise the closest it offers. Extra outputs are switched off so that
    // instruments send everything to the main one.
    void chooseLayout(bool sidechain) {
        using Set = juce::AudioChannelSet;
        auto& p = *instance_;
        // Audio Units cannot switch a bus off, but some allow to remove it.
        while (p.getBusCount(false) > 1 && p.canRemoveBus(false) && p.removeBus(false)) {}
        while (p.getBusCount(true) > 2 && p.canRemoveBus(true) && p.removeBus(true)) {}

        const auto off = Set::disabled(), mono = Set::mono(), stereo = Set::stereo();
        const int sideBus = isInstrument_ ? 0 : 1;      // the only input of an instrument is for foreign audio
        const std::vector<Set> side = sidechain ? std::vector<Set>{stereo, mono, off} : std::vector<Set>{off, stereo, mono};
        const std::vector<std::pair<Set, Set>> main = isInstrument_ ? std::vector<std::pair<Set, Set>>{{off, stereo}, {off, mono}}
                                                                    : std::vector<std::pair<Set, Set>>{{stereo, stereo}, {mono, stereo}, {mono, mono}, {stereo, mono}, {off, stereo}};
        for (const auto& [in, out] : main)
            for (const bool extras : {false, true})
                for (const auto& s : side) {
                    auto layout = p.getBusesLayout();
                    for (int i = 0; i < layout.inputBuses.size(); ++i)
                        if (i == sideBus) layout.inputBuses.getReference(i) = s;
                        else if (i == 0) layout.inputBuses.getReference(i) = in;
                        else if (!extras) layout.inputBuses.getReference(i) = off;
                    for (int i = 0; i < layout.outputBuses.size(); ++i)
                        if (i == 0) layout.outputBuses.getReference(i) = out;
                        else if (!extras) layout.outputBuses.getReference(i) = off;
                    if (p.setBusesLayout(layout)) return;
                }
        // It insists on something else, e.g. surround: the first two channels will have to do.
    }

    void readBuses() {
        const auto bus = [&](bool input, int index) {
            return index < instance_->getBusCount(input) ? Bus{instance_->getChannelIndexInProcessBlockBuffer(input, index, 0), instance_->getChannelCountOfBus(input, index)} : Bus{};
        };
        mainIn_ = isInstrument_ ? Bus{} : bus(true, 0);
        side_ = bus(true, isInstrument_ ? 0 : 1);
        mainOut_ = bus(false, 0);
        extraOut_.clear();
        for (int i = 1; i < instance_->getBusCount(false); ++i)
            if (const auto b = bus(false, i); b.channels > 0) extraOut_.push_back(b);
        wantsMidi_ = instance_->acceptsMidi();
        makesNotes_ = instance_->isMidiEffect() || (instance_->producesMidi() && instance_->getTotalNumOutputChannels() == 0);
    }

    // -------------------------------------------------------------------------------------- audio thread
    static void mute(float* left, float* right, int frames) noexcept {
        std::fill_n(left, frames, 0.0f);
        std::fill_n(right, frames, 0.0f);
    }

    void run(const ProcessInfo& info, EventBuffer& events, float* left, float* right) noexcept {
        if (std::exchange(flushNext_, false)) native_->flush();
        if (info.offline != nonRealtime_) {
            nonRealtime_ = info.offline;
            instance_->setNonRealtime(nonRealtime_);
        }
        if (makesNotes_) madeNotes_.clear();
        int next = 0;
        for (int start = 0; start < info.frames;) {
            const int frames = std::min(info.frames - start, maxFrames_);
            const bool last = start + frames == info.frames;
            midi_.clear();
            if (endNotesFirst_.exchange(false) && wantsMidi_) midi_.endNotes(0, true);
            for (; next < events.size() && (last || events[next].frame < start + frames); ++next) {
                const Event& e = events[next];
                if (e.type == Event::Type::allSoundOff) flushNext_ = true;
                if (wantsMidi_) midi_.add(e, std::clamp(e.frame - start, 0, frames - 1));
            }
            render(info, start, frames, left + start, right + start);
            start += frames;
        }
        if (makesNotes_) {
            events.clear();
            for (const auto& e : madeNotes_) events.add(e);
        }
    }

    void render(const ProcessInfo& info, int start, int frames, float* left, float* right) noexcept {
        io_.setSize(io_.getNumChannels(), frames, false, false, true);
        io_.clear();
        if (mainIn_.channels == 1) copyIn(left, right, true, mainIn_.channel, frames);
        else if (mainIn_.channels > 1) {
            copyIn(left, left, false, mainIn_.channel, frames);
            copyIn(right, right, false, mainIn_.channel + 1, frames);
        }
        if (side_.channels > 0 && info.sidechainL) {
            const float* l = info.sidechainL + start;
            const float* r = info.sidechainR ? info.sidechainR + start : l;
            copyIn(l, side_.channels == 1 ? r : l, side_.channels == 1, side_.channel, frames);
            if (side_.channels > 1) copyIn(r, r, false, side_.channel + 1, frames);
        }

        playHead_.update(info, sampleRate_, info.beat + start * std::max(0.0, info.bpm) / (60.0 * sampleRate_), frames, hasTimeline_ ? &timeline_ : nullptr);
        bool fine = true;
        try {
            if (bypassed_) instance_->processBlockBypassed(io_, midi_.buffer());
            else instance_->processBlock(io_, midi_.buffer());
            failures_ = 0;
        } catch (...) {
            ++failures_;
            fine = false;
        }

        if (makesNotes_ && fine)
            for (const auto message : midi_.buffer())
                for (auto e : decodeMidi(message.data, message.numBytes)) {
                    e.frame = start + std::clamp(message.samplePosition, 0, frames - 1);
                    madeNotes_.add(e);
                }
        if (mainOut_.channels == 0 && extraOut_.empty()) {
            if (isInstrument_) mute(left, right, frames);
            return;     // it only looks at the audio, or has nothing to do with it
        }

        fine = fine && copyOut(left, right, frames);
        if (fine) {
            badRun_ = 0;
            return;
        }
        mute(left, right, frames);
        visuals.values[0].store(static_cast<float>(++badBlocks_), std::memory_order_relaxed);
        // Impossible numbers stay in a filter for ever. Clearing it usually brings the plug-in back.
        if (badRun_++ % 100 == 0) flushNext_ = true;
    }

    // Copies one channel, or the middle of two, and keeps broken samples of the device before it out.
    void copyIn(const float* a, const float* b, bool mix, int channel, int frames) noexcept {
        float* out = io_.getWritePointer(channel);
        for (int i = 0; i < frames; ++i) {
            const float x = mix ? 0.5f * (a[i] + b[i]) : a[i];
            out[i] = std::abs(x) <= 1.0e6f ? x : 0.0f;
        }
    }

    // Returns false when the plug-in has produced samples that must not get into the mix.
    bool copyOut(float* left, float* right, int frames) noexcept {
        mute(left, right, frames);
        const auto add = [&](const Bus& bus) {
            const float* l = io_.getReadPointer(bus.channel);
            const float* r = io_.getReadPointer(bus.channel + (bus.channels > 1 ? 1 : 0));
            for (int i = 0; i < frames; ++i) {
                left[i] += l[i];
                right[i] += r[i];
            }
        };
        if (mainOut_.channels > 0) add(mainOut_);
        for (const auto& bus : extraOut_) add(bus);     // these could not be switched off, so somebody may have routed sound there
        bool sane = true;
        for (int i = 0; i < frames; ++i) sane &= std::abs(left[i]) <= kRunaway && std::abs(right[i]) <= kRunaway;   // false for NaN too
        return sane;
    }

    // ---------------------------------------------------------------------------------------------- data
    std::unique_ptr<juce::AudioPluginInstance> instance_;
    std::unique_ptr<PluginNative> native_;
    bool isInstrument_ = false, hasBypass_ = false;

    // Fixed after construction, apart from names (message thread) and values.
    std::vector<ParamSpec> specs_;
    std::vector<Parameter> parameters_;
    std::map<std::string, int, std::less<>> index_;
    std::vector<int> fromSource_;                       // position in the plug-in's list -> ours, -1 = left out
    int bypassIndex_ = -1;
    std::unique_ptr<Live[]> live_;
    mutable std::atomic<bool> anyWaiting_{false};

    // Set by any thread, reported by the timer
    std::atomic<bool> latencyDirty_{false}, namesDirty_{false}, programDirty_{false}, stateDirty_{false};
    std::atomic<int> latency_{0};
    std::atomic<double> tail_{0.0};
    std::atomic<std::uint32_t> ticks_{0}, settlingSince_{0};
    std::atomic<bool> restoring_{false};
    bool anyTouched_ = false;                           // message thread
    int reportedLatency_ = 0;
    std::pair<int, juce::String> program_;

    // The message thread holds the guard while it changes what follows, the audio thread during a block.
    juce::SpinLock guard_;
    bool ready_ = false, offline_ = false, preparedOffline_ = false, hasSidechain_ = false;
    std::atomic<bool> wantsSidechain_{false};
    std::atomic<double> sampleRate_{0.0};
    int maxFrames_ = 0;
    Bus mainIn_, side_, mainOut_;
    std::vector<Bus> extraOut_;
    bool wantsMidi_ = false, makesNotes_ = false;

    // Audio thread
    juce::AudioBuffer<float> io_;
    MidiWriter midi_;
    EventBuffer madeNotes_;
    PlayHead playHead_;
    PluginTimeline timeline_;
    bool hasTimeline_ = false, bypassed_ = false, flushNext_ = false;
    std::atomic<bool> nonRealtime_{false};
    std::atomic<bool> endNotesFirst_{false};            // also set by prepare()
    int failures_ = 0, badRun_ = 0, badBlocks_ = 0;
};

}  // namespace

std::unique_ptr<PluginProcessor> wrapPlugin(std::unique_ptr<juce::AudioPluginInstance> instance) { return std::make_unique<PluginInstance>(std::move(instance)); }

}  // namespace bitlody::host
