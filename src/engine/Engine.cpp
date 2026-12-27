// The engine as the rest of the program sees it. Everything here runs on the message thread and connects the
// parts: DeviceRack (running devices), ClipAudio (audio of clips), PlanBuilder (what is played), Playback (the
// audio callback), AudioOutput (hardware), Recorder and Renderer.
#include "engine/Engine.h"

#include "core/Edit.h"
#include "engine/ClipAudio.h"
#include "engine/Freeze.h"
#include "engine/DeviceRack.h"
#include "engine/Renderer.h"
#include "engine/graph/PlanBuilder.h"
#include "engine/live/AudioOutput.h"
#include "engine/live/Playback.h"
#include "engine/live/Recorder.h"

#include <juce_events/juce_events.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <mutex>
#include <set>
#include <utility>

namespace bitlody {

using namespace engine;

namespace {

constexpr int kBusyHz = 30, kIdleHz = 3;        // how often the engine looks after itself
constexpr double kBusyFor = 2.0;                // seconds after something happened
constexpr double kGestureEnds = 1.0;            // seconds after the last movement of a knob in a plug-in window
constexpr double kStateSettles = 0.5;           // the same for changes that are not parameters
constexpr double kInputsLinger = 10.0;          // seconds after which audio inputs that nobody uses are closed

double now() noexcept { return juce::Time::getMillisecondCounterHiRes() * 0.001; }

// Is there a difference that can be heard?
bool soundDiffers(const Project& a, const Project& b) {
    const auto all = [](const auto& x, const auto& y, auto&& same) { return std::equal(x.begin(), x.end(), y.begin(), y.end(), same); };
    return !all(a.tracks, b.tracks, [](const auto& x, const auto& y) { return x.same(y); }) || !a.master.same(b.master) || a.swing != b.swing
        || a.loop.enabled != b.loop.enabled || a.loop.start != b.loop.start || a.loop.end != b.loop.end
        || !all(a.media, b.media, [](const Media& x, const Media& y) { return x.id == y.id && x.file == y.file; })
        || !all(a.meters, b.meters, [](const Meter& x, const Meter& y) { return x.pos == y.pos && x.num == y.num && x.den == y.den; })
        || !all(a.tempo, b.tempo, [](const TempoPoint& x, const TempoPoint& y) { return x.pos == y.pos && x.bpm == y.bpm && x.ramp == y.ramp; });
}

bool isAutomated(const Project& project, DeviceId device, const std::string& param) {
    const Track* owner = nullptr;
    if (project.findDevice(device, &owner) == nullptr) return false;
    return std::any_of(owner->automation.begin(), owner->automation.end(), [&](const auto& l) { return l->enabled && !l->points.empty() && l->target.device == device && l->target.param == param; });
}

}  // namespace

struct Engine::Impl final : private juce::AsyncUpdater, private juce::Timer {
    Impl(Engine& e, Document& d, Options o)
        : self(e), doc(d), options(std::move(o)), specs(options.devices != nullptr ? *options.devices : builtinDevices()), plugins(options.settingsDir, options.scannerProgram),
          rack(rackSetup()), clips([this](const Media& m) { return media.load(m); }, 2), recorder(d, media), renderer(rendererSetup()),
          output(playback, options.settingsDir, [this](const Playback::Format& f, const juce::AudioWorkgroup& w) { start(f, w); }) {
        if (options.settingsDir != juce::File()) media.setUnsavedRoot(options.settingsDir.getChildFile("Unsaved"));
        media.filesInUse = [this] { return filesInUse(); };
        rack.news = [this] {
            rackNews = true;
            later();
        };
        rack.edited = [this](DeviceId id, int index) { pluginEdited(id, index); };
        clips.arrived = [this] {
            clipNews = true;
            later();
        };
        recorder.problem = [this](const std::string& text) { self.problem(text); };
        connections.push_back(doc.changed.connect([this](const DocumentChange& c) { follow(c); }));
        connections.push_back(midi.devicesChanged.connect([this] { rebuild(); }));
        connections.push_back(plugins.catalogChanged.connect([this] { rack.retryMissing([this](const PluginRef& ref) { return plugins.resolve(ref) != nullptr; }); }));

        applySettings();
        playback.order(stopped({}, 0.0));
        start({}, {});                      // ready to be pumped, also when there will never be a device
        rack.follow(playbackProject(doc.snapshot()));
        rebuild();
        midi.setSink([this](const LiveMidi& m) {
            LiveEvent e;
            e.event = m.event;
            e.device = m.device;
            playback.live.push(e, m.time);
        });
        if (options.openAudioDevice) output.open();
        lookAfterInputs();
        hasMessageLoop = juce::MessageManager::getInstanceWithoutCreating() != nullptr;
        stayAwake();
    }

    ~Impl() override {
        closing = true;
        stopTimer();
        connections.clear();
        midi.setSink({});
        if (recorder.active()) {            // the song is about to go as well
            playback.orderNow(stopped(playback.lastOrder(), 0.0));
            recorder.abort();
        }
        cancelPendingUpdate();
    }

    // ------------------------------------------------------------------------- following the song
    DeviceRack::Setup rackSetup() {
        DeviceRack::Setup s;
        s.specs = &specs;
        s.createPlugin = pluginFactory();
        s.loadMedia = [this](const Media& m) { return media.load(m); };
        s.loadFile = [this](const std::string& path) { return media.loadFile(juce::File(juce::String::fromUTF8(path.c_str()))); };
        return s;
    }
    Renderer::Setup rendererSetup() {
        const auto s = rackSetup();
        return {s.specs, s.createPlugin, s.loadMedia, s.loadFile};
    }
    std::function<void(const PluginRef&, double, int, DeviceRack::PluginDone)> pluginFactory() {
        if (options.createPlugin) return options.createPlugin;
        return [this](const PluginRef& ref, double rate, int frames, DeviceRack::PluginDone done) { plugins.create(ref, rate, frames, std::move(done)); };
    }

    void follow(const DocumentChange& change) {
        if (change.kind == DocumentChange::Kind::load) {
            load();
            return;
        }
        // A relink keeps the media id and all clip identities. Refresh cached sources nevertheless.
        if (change.before->media.size() == change.after->media.size() &&
            !std::equal(change.before->media.begin(), change.before->media.end(), change.after->media.begin(),
                [](const Media& a, const Media& b) { return a.id == b.id && a.file == b.file; })) {
            clips.clear();
            builder.clear();
        }
        rack.follow(playbackProject(change.after));
        if (soundDiffers(*change.before, *change.after)) rebuild();
        // Times and tempo of the place where the song stands may be others now.
        if (auto order = playback.lastOrder(); !order.playing) {
            ++order.jump;
            order.at = placeAt(playback.state().at.tick);
            playback.order(order);
        }
        lookAfterInputs();
    }

    void load() {
        const auto order = stopped(playback.lastOrder(), 0.0);
        if (recorder.active()) {
            playback.orderNow(order);
            recorder.abort();
        }
        returnTo = 0.0;
        stateEdits.clear();
        gestureKey.clear();
        rack.clear();
        clips.clear();
        builder.clear();
        rack.follow(playbackProject(doc.snapshot()));
        auto plan = build(playback.format().sampleRate);
        {
            const Playback::Pause pause(playback);
            playback.order(order);
            playback.restart(pause, playback.format(), std::move(plan));
        }
        lookAfterInputs();
        stayAwake();
    }

    // An audio device begins to play, maybe with another sample rate or block size.
    void start(const Playback::Format& format, const juce::AudioWorkgroup& group) {
        endRecording(true);                 // its files have the old rate
        workgroup = group;
        if (!openingInputs) {
            inputsNeeded = false;           // this device has to be asked for its inputs again
            later();
        }
        const Playback::Pause pause(playback);
        rack.prepare(format.sampleRate, format.longestRun());
        builder.clear();                    // delays, fades and meters count frames of the old rate
        playback.restart(pause, format, build(format.sampleRate));
        playback.setWorkers(pause, workers(format));
    }

    std::unique_ptr<const Plan> build(double sampleRate) {
        const ProjectPtr project = playbackProject(doc.snapshot());
        PlanBuilder::Request r{*project, sampleRate};
        r.loop = true;
        r.chaseNotes = settings.chaseNotes;
        r.device = [this](DeviceId id) { return rack.playable(id); };
        r.clipSource = [&](const Clip& clip, const SongTime& time) { return clips.source(clip, *project, time); };
        r.midiInput = [this](const std::string& name) { return midiInput(name); };
        clips.begin();
        auto plan = builder.build(r);
        clips.end();

        auto states = std::make_shared<States>();
        for (const TrackPlan& t : plan->tracks) (*states)[t.state->id] = t.state;
        {
            const std::lock_guard lock(statesMutex);
            running = std::move(states);
            master = plan->tracks.back().state;
        }
        const auto before = std::exchange(warnings, plan->warnings);
        for (const auto& w : warnings)
            if (std::find(before.begin(), before.end(), w) == before.end()) self.problem(w);
        return plan;
    }

    void rebuild() {
        playback.follow(build(playback.format().sampleRate));
        stayAwake();
    }

    int midiInput(const std::string& name) const {
        const auto inputs = midi.inputs();
        for (std::size_t i = 0; i < inputs.size(); ++i)
            if (inputs[i].name == name && inputs[i].connected) return static_cast<int>(i);
        return LiveRouting::kNoDevice;
    }

    std::vector<std::string> filesInUse() const {
        std::set<std::string> files;
        const auto add = [&](const Project& p) {
            for (const auto& m : p.media) files.insert(m.file);
        };
        add(doc.project());
        for (const auto& entry : doc.history()) {
            add(*entry.before);
            add(*entry.after);
        }
        return {files.begin(), files.end()};
    }

    // --------------------------------------------------------------------------------- settings
    Workers::Settings workers(const Playback::Format& format) const {
        // Half of the cores: on the others run the user interface, the system, and the slow cores of some machines.
        const int automatic = output.running() || options.openAudioDevice ? std::clamp(juce::SystemStats::getNumCpus() / 2 - 1, 0, 7) : 0;
        return {settings.workerThreads < 0 ? automatic : settings.workerThreads, true, format.sampleRate, format.blockFrames, workgroup};
    }

    void applySettings() {
        playback.setMetronome(settings.metronome, static_cast<float>(dbToGain(settings.metronomeDb)));
        playback.setKeysFollowFocus(settings.followComputerKeyboard);
        playback.setThreads(settings.workerThreads < 0 ? Graph::Threads::automatic : settings.workerThreads == 0 ? Graph::Threads::single : Graph::Threads::all);
    }

    void change(EngineSettings next) {
        next.metronomeDb = std::clamp(std::isfinite(next.metronomeDb) ? next.metronomeDb : -9.0, kSilenceDb, 12.0);
        next.countInBars = std::clamp(next.countInBars, 0, 8);
        next.workerThreads = std::clamp(next.workerThreads, -1, Workers::kMaxThreads);
        const auto before = std::exchange(settings, next);
        applySettings();
        if (before.workerThreads != settings.workerThreads) {
            const Playback::Pause pause(playback);
            playback.setWorkers(pause, workers(playback.format()));
        }
        if (before.chaseNotes != settings.chaseNotes) rebuild();
    }

    // -------------------------------------------------------------------------------- transport
    SongPlace placeAt(double tick) const {
        const TempoMap map(doc.project());
        return {tick, map.ticksToSeconds(tick), map.bpmAt(tick)};
    }

    TransportOrder stopped(TransportOrder order, double tick) const {
        order.playing = order.recording = false;
        order.take = nullptr;
        order.countIn = 0;
        ++order.jump;
        order.at = placeAt(tick);
        return order;
    }

    void play(double tick, Take* take, int countIn) {
        auto order = playback.lastOrder();
        ++order.start;
        ++order.jump;
        order.at = placeAt(tick);
        order.playing = true;
        order.recording = take != nullptr;
        order.take = take;
        order.countIn = countIn;
        returnTo = tick;
        playback.order(order);
        stayAwake();
    }

    void stop(bool goBack) {
        const auto state = playback.state();
        const double tick = goBack ? returnTo : state.at.tick;
        if (recorder.active()) endRecording(false);
        if (playback.lastOrder().playing || goBack) playback.order(stopped(playback.lastOrder(), tick));
        stayAwake();
    }

    void locate(double tick) {
        endRecording(true);
        auto order = playback.lastOrder();
        ++order.jump;
        order.at = placeAt(tick);
        returnTo = tick;
        playback.order(order);
        stayAwake();
    }

    void record() {
        if (recorder.active()) return;
        lookAfterInputs(true);
        const auto state = playback.state();
        Take* take = recorder.begin(state.at.tick, playback.format().sampleRate, output.inputs(), focus);
        if (take != nullptr) output.hold(true);
        if (!playback.lastOrder().playing) {
            const auto meter = TempoMap(doc.project()).meterAt(static_cast<Tick>(state.at.tick));
            play(state.at.tick, take, take != nullptr ? settings.countInBars * meter.num : 0);
            return;
        }
        // The song is running already: recording just joins in.
        auto order = playback.lastOrder();
        order.recording = take != nullptr;
        order.take = take;
        playback.order(order);
        stayAwake();
    }

    // Takes the recording away from the audio thread and adds it to the song. playOn: the song goes on, unless it
    // had not begun yet.
    void endRecording(bool playOn) {
        if (!recorder.active()) return;
        auto order = playback.lastOrder();
        const auto state = playback.state();
        if (playOn && state.countIn == 0) {
            order.recording = false;
            order.take = nullptr;
        } else {
            order = stopped(order, state.at.tick);
        }
        playback.orderNow(order);
        recorder.finish();
    }

    // -------------------------------------------------------------------------- audio inputs
    void lookAfterInputs(bool atOnce = false) {
        const auto& tracks = doc.project().tracks;
        const bool needed = std::any_of(tracks.begin(), tracks.end(), [](const auto& t) { return t->type == TrackType::audio && (t->monitor == MonitorMode::on || t->armed); });
        if (needed) inputsUsedAt = now();
        if (needed && (!inputsNeeded || (atOnce && output.inputs() == 0))) {
            inputsNeeded = openingInputs = true;
            output.needInputs(true);
            openingInputs = false;
        } else if (!needed) {
            inputsNeeded = false;
            if (output.inputs() > 0 && now() - inputsUsedAt > kInputsLinger && !playback.lastOrder().playing) output.needInputs(false);
        }
    }

    // ------------------------------------------------------------------------------- plug-ins
    void pluginEdited(DeviceId id, int index) {
        if (doc.project().findDevice(id) == nullptr) return;
        stayAwake();
        if (index < 0) {
            stateEdits[id] = now();
            return;
        }
        const auto value = rack.takeEdit(id, index);
        if (!value) return;
        const ParamSpec& spec = rack.slot(id)->params()[static_cast<std::size_t>(index)];
        gestureKey = "param:" + id.str() + "." + spec.id;
        gestureAt = now();
        (void)doc.edit({spec.name, Actor::user(), gestureKey}, [&](Project& p) -> Result<void> {
            Track* track = nullptr;
            p.editDevice(id, &track)->params[spec.id] = *value;
            // The hand wins over automation, as it does for the knobs of Bitlody itself.
            for (auto& lane : track->automation)
                if (lane->enabled && lane->target.device == id && lane->target.param == spec.id) lane.edit().enabled = false;
            return {};
        });
    }

    // Something other than a parameter has changed, such as the preset: the state replaces everything.
    void takeStateEdits(double olderThan) {
        for (auto it = stateEdits.begin(); it != stateEdits.end();) {
            if (now() - it->second < olderThan) {
                ++it;
                continue;
            }
            const DeviceId id = it->first;
            it = stateEdits.erase(it);
            const Device* device = doc.project().findDevice(id);
            if (device == nullptr || plugin(id) == nullptr) continue;
            const auto state = rack.takeState(id, true);
            if (!state) continue;
            (void)doc.edit({"Change " + device->name}, [&](Project& p) -> Result<void> {
                Device* d = p.editDevice(id);
                d->pluginState = *state;
                d->params.clear();
                return {};
            });
        }
    }

    void capturePluginStates() {
        takeStateEdits(0.0);
        std::vector<std::pair<DeviceId, std::unique_ptr<Cow<std::string>>>> states;
        for (const auto& [id, plugin] : rack.plugins())
            if (auto state = rack.takeState(id, false)) states.emplace_back(id, std::move(state));
        if (states.empty()) return;
        (void)doc.edit({"Plug-in settings", Actor::system(), {}, false}, [&](Project& p) -> Result<void> {
            for (const auto& [id, state] : states)
                if (Device* d = p.editDevice(id)) d->pluginState = *state;
            return {};
        });
    }

    PluginProcessor* plugin(DeviceId id) const {
        const auto slot = rack.slot(id);
        return slot ? slot->plugin() : nullptr;
    }

    // ----------------------------------------------------------------------------- housekeeping
    void later() {
        if (!closing && juce::MessageManager::getInstanceWithoutCreating() != nullptr) triggerAsyncUpdate();
    }
    void handleAsyncUpdate() override { tidy(); }
    void timerCallback() override { tidy(); }

    void stayAwake() {
        awakeUntil = now() + kBusyFor;
        pace();
    }
    void pace() {
        const int wanted = recorder.active() || renderer.busy() || now() < awakeUntil ? kBusyHz : kIdleHz;
        if (hasMessageLoop && wanted != hz) startTimerHz(hz = wanted);
    }

    // Everything that happens between the calls from outside: picks up what other threads have finished.
    void tidy() {
        if (std::exchange(tidying, true)) return;
        rackNews = false;
        const auto changed = rack.poll();
        if (const bool arrived = clipNews.exchange(false); arrived || !changed.empty()) rebuild();
        for (const DeviceId id : changed) self.deviceChanged(id);
        takeStateEdits(kStateSettles);
        if (!gestureKey.empty() && now() - gestureAt > kGestureEnds) {
            if (const auto& history = doc.history(); !history.empty() && history.back().mergeKey == gestureKey) doc.endGesture();
            gestureKey.clear();
        }
        recorder.poll();
        renderer.poll();
        playback.collect();
        playback.preview.collect();
        output.hold(recorder.active());
        lookAfterInputs();
        pace();
        tidying = false;
    }

    // Without a message loop: waits for everything that would arrive through it.
    void settle() {
        for (int i = 0; i < 10; ++i) {
            rack.wait();
            clips.wait();
            if (!rackNews && !clipNews) break;
            tidy();
        }
        playback.preview.wait();
    }

    void pump(int frames, float* left, float* right) {
        settle();
        const bool byItself = output.ticking();     // then a device does the work, and there is nothing to hear here
        const int block = playback.format().blockFrames;
        std::vector<float> l(static_cast<std::size_t>(block)), r(l);
        for (int done = 0; done < frames;) {
            const int n = std::min(frames - done, block);
            float* toL = left != nullptr ? left + done : l.data();
            float* toR = right != nullptr ? right + done : r.data();
            if (byItself) {
                clearAudio(toL, n);
                clearAudio(toR, n);
            } else {
                playback.process(nullptr, 0, toL, toR, n, 0.0);
            }
            done += n;
        }
        tidy();
    }

    std::shared_ptr<const TrackState> state(TrackId track) const {
        const std::lock_guard lock(statesMutex);
        const auto it = running->find(track);
        return it != running->end() ? it->second : nullptr;
    }

    Engine& self;
    Document& doc;
    const Options options;
    const std::vector<DeviceSpec>& specs;
    EngineSettings settings;
    TrackId focus;
    double returnTo = 0.0;                          // tick
    juce::AudioWorkgroup workgroup;

    using States = std::map<TrackId, std::shared_ptr<const TrackState>>;
    mutable std::mutex statesMutex;                 // for the next two, which are read by any thread
    std::shared_ptr<const States> running = std::make_shared<const States>();
    std::shared_ptr<const TrackState> master;
    std::vector<std::string> warnings;              // of the last plan

    std::map<DeviceId, double> stateEdits;          // when the plug-in changed
    std::string gestureKey;                         // of the knob in a plug-in window that was turned last
    double gestureAt = 0.0;
    double awakeUntil = 0.0, inputsUsedAt = 0.0;
    int hz = 0;
    bool hasMessageLoop = false, tidying = false;
    bool inputsNeeded = false, openingInputs = false;
    std::atomic<bool> closing{false}, rackNews{false}, clipNews{false};

    // The order matters: what comes later uses what comes earlier, and is destroyed first.
    MediaPool media;
    PluginHost plugins;
    MidiHub midi;
    Playback playback;
    DeviceRack rack;
    ClipAudio clips;
    PlanBuilder builder;
    Recorder recorder;
    Renderer renderer;
    AudioOutput output;
    std::vector<Connection> connections;
};

Engine::Engine(Document& document, Options options) : impl_(std::make_unique<Impl>(*this, document, std::move(options))) {}
Engine::~Engine() = default;

MediaPool& Engine::media() noexcept { return impl_->media; }
PluginHost& Engine::plugins() noexcept { return impl_->plugins; }
MidiHub& Engine::midi() noexcept { return impl_->midi; }
juce::AudioDeviceManager& Engine::audioDevices() noexcept { return impl_->output.manager(); }
std::string Engine::audioError() const { return impl_->options.openAudioDevice ? impl_->output.error() : std::string(); }
std::string Engine::inputError() const { return impl_->output.inputError(); }

EngineSettings Engine::settings() const { return impl_->settings; }
void Engine::setSettings(const EngineSettings& settings) { impl_->change(settings); }

// ------------------------------------------------------------------------------------- transport
TransportInfo Engine::transport() const noexcept {
    const auto s = impl_->playback.state();
    return {s.playing, s.recording, s.countIn, s.at.tick, s.at.seconds, s.at.bpm};
}

void Engine::play() {
    if (!impl_->playback.lastOrder().playing) impl_->play(impl_->playback.state().at.tick, nullptr, 0);
}
void Engine::playFrom(Tick tick) {
    impl_->endRecording(true);
    impl_->play(static_cast<double>(std::clamp<Tick>(tick, 0, edit::kMaxPosition)), nullptr, 0);
}
void Engine::stop() { impl_->stop(false); }
void Engine::stopAndReturn() { impl_->stop(true); }
void Engine::setPosition(Tick tick) { impl_->locate(static_cast<double>(std::clamp<Tick>(tick, 0, edit::kMaxPosition))); }
void Engine::record() { impl_->record(); }

void Engine::panic() {
    auto order = impl_->playback.lastOrder();
    ++order.panic;
    impl_->playback.order(order);
    impl_->playback.preview.stop();
}

// ------------------------------------------------------------------------------------ live input
void Engine::setKeyboardFocus(TrackId track) {
    impl_->focus = track;
    impl_->playback.setFocus(track);
}
TrackId Engine::keyboardFocus() const noexcept { return impl_->focus; }

void Engine::auditionNote(TrackId track, int pitch, int velocity, bool on) {
    if (!track || pitch < 0 || pitch > 127) return;
    LiveEvent e;
    e.track = track.value;
    e.event.type = on ? Event::Type::noteOn : Event::Type::noteOff;
    e.event.pitch = static_cast<std::uint8_t>(pitch);
    e.event.value = on ? static_cast<float>(std::clamp(velocity, 1, 127)) / 127.0f : 0.0f;
    impl_->playback.live.push(e, 0.0);
}
void Engine::auditionNotesOff() {
    LiveEvent e;
    e.track = LiveEvent::kReleaseAuditioned;
    impl_->playback.live.push(e, 0.0);
}

void Engine::previewFile(const juce::File& file, double gainDb) {
    impl_->playback.preview.play(file, static_cast<float>(dbToGain(std::min(gainDb, 12.0))), impl_->playback.format().sampleRate);
    impl_->stayAwake();
}
void Engine::stopPreview() { impl_->playback.preview.stop(); }
bool Engine::isPreviewing() const noexcept { return impl_->playback.preview.playing(); }

// -------------------------------------------------------------------------------------- metering
namespace {
MeterReading readingOf(const TrackState* state) noexcept {
    if (state == nullptr) return {};
    const auto r = state->meter.read();
    return {r.peakL, r.peakR, r.rmsL, r.rmsR};
}
}  // namespace

MeterReading Engine::meter(TrackId track) const noexcept { return readingOf(impl_->state(track).get()); }
MeterReading Engine::masterMeter() const noexcept {
    const std::lock_guard lock(impl_->statesMutex);
    return readingOf(impl_->master.get());
}
const ScopeBuffer& Engine::masterScope() const noexcept { return impl_->playback.scope; }
double Engine::cpuLoad() const noexcept { return impl_->playback.load(); }
int Engine::dropouts() const noexcept { return impl_->playback.overruns() + impl_->output.dropouts(); }
double Engine::sampleRate() const noexcept { return impl_->playback.format().sampleRate; }
int Engine::blockSize() const noexcept { return impl_->playback.format().blockFrames; }
double Engine::latencyMs() const noexcept {
    const auto& format = impl_->playback.format();
    return 1000.0 * (format.outputLatency + impl_->playback.graphLatency()) / format.sampleRate;
}
std::uint32_t Engine::noteCounter(TrackId track) const noexcept {
    const auto state = impl_->state(track);
    return state ? state->notesStarted.load(std::memory_order_relaxed) : 0;
}

// --------------------------------------------------------------------------------------- devices
DeviceStatus Engine::deviceStatus(DeviceId device) const {
    auto status = impl_->rack.status(device);
    if (status.state == DeviceState::missing) {
        const Track* owner = nullptr;
        if (impl_->doc.project().findDevice(device, &owner) && owner->frozenMedia)
            return {DeviceState::ready, "Frozen"};
    }
    return status;
}

std::vector<ParamSpec> Engine::deviceParams(DeviceId device) const {
    const auto slot = impl_->rack.slot(device);
    return slot ? slot->params() : std::vector<ParamSpec>{};
}

double Engine::paramValue(DeviceId device, const std::string& param) const {
    const auto slot = impl_->rack.slot(device);
    const Device* model = impl_->doc.project().findDevice(device);
    const int index = slot ? slot->paramIndex(param) : -1;
    if (index < 0 || model == nullptr) return 0.0;
    if (isAutomated(impl_->doc.project(), device, param))
        if (const float live = slot->liveValue(index); !std::isnan(live)) return live;
    // What was set last, even if the audio thread has not come to it yet.
    if (const auto it = model->params.find(param); it != model->params.end()) return it->second;
    return slot->plugin() != nullptr ? slot->plugin()->paramValue(index) : slot->params()[static_cast<std::size_t>(index)].def;
}

std::string Engine::paramText(DeviceId device, const std::string& param, double value) const {
    const auto slot = impl_->rack.slot(device);
    const int index = slot ? slot->paramIndex(param) : -1;
    if (index < 0) return {};
    return slot->plugin() != nullptr ? slot->plugin()->paramText(index, value) : slot->params()[static_cast<std::size_t>(index)].format(value);
}

std::shared_ptr<const DeviceVisuals> Engine::visuals(DeviceId device) const {
    const auto slot = impl_->rack.slot(device);
    return slot ? std::shared_ptr<const DeviceVisuals>(slot, &slot->processor().visuals) : nullptr;
}

PluginProcessor* Engine::plugin(DeviceId device) const { return impl_->plugin(device); }
void Engine::capturePluginStates() { impl_->capturePluginStates(); }

// ------------------------------------------------------------------------------------- rendering
std::shared_ptr<RenderJob> Engine::render(RenderRequest request, std::function<void(Result<RenderResult>)> done) {
    if (!request.project) {
        impl_->capturePluginStates();
        request.project = impl_->doc.settled();
    }
    auto job = impl_->renderer.start(std::move(request), impl_->settings.chaseNotes, std::move(done));
    impl_->stayAwake();
    return job;
}

void Engine::pump(int frames, float* left, float* right) { impl_->pump(frames, left, right); }

}  // namespace bitlody
