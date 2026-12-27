#include "engine/DeviceRack.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>

namespace bitlody::engine {

namespace {

constexpr double kKeepRemoved = 60.0;           // seconds
constexpr double kSettling = 2.0;               // seconds in which a plug-in reacts to a new state
constexpr std::size_t kMostStates = 16;         // see Entry::states

double now() noexcept { return juce::Time::getMillisecondCounterHiRes() * 0.001; }

// Media that are new, gone or stored in another file.
std::set<MediaId> changedFiles(const std::vector<Media>& a, const std::vector<Media>& b) {
    const auto same = [](const Media& x, const Media& y) { return x.id == y.id && x.file == y.file; };
    if (std::equal(a.begin(), a.end(), b.begin(), b.end(), same)) return {};
    std::set<MediaId> out;
    const auto compare = [&](const std::vector<Media>& from, const std::vector<Media>& with) {
        for (const auto& m : from)
            if (std::none_of(with.begin(), with.end(), [&](const Media& other) { return same(m, other); })) out.insert(m.id);
    };
    compare(a, b);
    compare(b, a);
    return out;
}

bool samePlugin(const Device& a, const Device& b) noexcept { return a.type == b.type && a.plugin.identifier == b.plugin.identifier && a.plugin.format == b.plugin.format; }

}  // namespace

DeviceRack::DeviceRack(Setup setup) : setup_(std::move(setup)), background_(std::make_unique<Background>("Bitlody samples", setup_.threads)) {}

DeviceRack::~DeviceRack() {
    alive_.reset();
    background_.reset();
}

const DeviceSpec* DeviceRack::spec(const std::string& type) const noexcept {
    for (const auto& s : *setup_.specs)
        if (s.type == type) return &s;
    return nullptr;
}

std::shared_ptr<DeviceSlot> DeviceRack::slot(DeviceId device) const {
    const auto it = entries_.find(device);
    return it != entries_.end() ? it->second.slot : nullptr;
}

std::shared_ptr<DeviceSlot> DeviceRack::playable(DeviceId device) const {
    const auto it = entries_.find(device);
    return it != entries_.end() && it->second.status.state != DeviceState::loading ? it->second.slot : nullptr;
}

DeviceStatus DeviceRack::status(DeviceId device) const {
    const auto it = entries_.find(device);
    return it != entries_.end() ? it->second.status : DeviceStatus{DeviceState::missing, "There is no such device in the song."};
}

bool DeviceRack::loadingPlugins() const {
    return std::any_of(entries_.begin(), entries_.end(), [](const auto& item) { return item.second.ticket != 0; });
}

std::vector<std::pair<DeviceId, PluginProcessor*>> DeviceRack::plugins() const {
    std::vector<std::pair<DeviceId, PluginProcessor*>> out;
    for (const auto& [id, e] : entries_)
        if (e.slot && e.slot->plugin()) out.emplace_back(id, e.slot->plugin());
    return out;
}

void DeviceRack::note(DeviceId device) {
    if (std::find(changed_.begin(), changed_.end(), device) == changed_.end()) changed_.push_back(device);
}

// ------------------------------------------------------------------------------- following the song
void DeviceRack::follow(ProjectPtr project, const std::function<bool(const Track&, const Device&)>& wanted) {
    const ProjectPtr before = std::exchange(project_, std::move(project));
    const Project& p = *project_;
    const auto files = before ? changedFiles(before->media, p.media) : std::set<MediaId>{};
    ++pass_;
    const auto visit = [&](const Track& track) {
        for (const auto& d : track.devices)
            if (!wanted || wanted(track, *d)) update(d, files);
        anchorAutomated(track);
    };
    for (const auto& track : p.tracks) visit(*track);
    visit(*p.master);
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (it->second.pass == pass_) {
            ++it;
            continue;
        }
        it->second.removedAt = now();
        removed_.erase(it->first);
        removed_.insert(entries_.extract(it++));
    }
    if (!changed_.empty() && news) news();
}

void DeviceRack::update(const Cow<Device>& model, const std::set<MediaId>& files) {
    const DeviceId id = model->id;
    auto it = entries_.find(id);
    if (it == entries_.end()) {
        if (auto known = removed_.extract(id)) {
            it = entries_.insert(std::move(known)).position;
            note(id);
        } else {
            it = entries_.try_emplace(id).first;
            create(it->second, model);
        }
    }
    Entry& e = it->second;
    e.pass = pass_;
    const Cow<Device> before = std::exchange(e.model, model);
    if (!samePlugin(*before, *model)) {
        e = Entry{};
        e.pass = pass_;
        create(e, model);
        note(id);
        return;
    }
    if (!e.slot) return;                // arrive() takes the model as it is then
    if (e.slot->plugin()) {
        if (!before.same(model)) updatePlugin(e, *before);
        return;
    }
    if (!before.same(model)) {
        const auto& params = e.slot->params();
        for (std::size_t i = 0; i < params.size(); ++i) {
            const auto value = model->params.find(params[i].id);
            e.slot->turnKnob(static_cast<int>(i), static_cast<float>(value != model->params.end() ? params[i].clamp(value->second) : params[i].def));
        }
    }
    const bool newState = !before->state.same(model->state) && *before->state != *model->state;
    if (newState || std::any_of(e.used.begin(), e.used.end(), [&](MediaId used) { return files.count(used) > 0; })) load(e);
}

void DeviceRack::create(Entry& e, const Cow<Device>& model) {
    e.model = model;
    if (model->isPlugin()) {
        if (project_->bypassPlugins) {
            e.status = {DeviceState::failed, "External plug-ins are bypassed for this session."};
            return;
        }
        if (!setup_.createPlugin) {
            e.status = {DeviceState::missing, "Plug-ins are not available here."};
            return;
        }
        e.status = {DeviceState::loading, {}};
        e.ticket = ++tickets_;
        // The answer may come before the call returns, or when nobody is interested any more.
        setup_.createPlugin(model->plugin, sampleRate_, maxFrames_, [this, alive = std::weak_ptr<bool>(alive_), id = model->id, ticket = e.ticket](Result<std::unique_ptr<PluginProcessor>> r) {
            if (!alive.expired()) arrive(id, ticket, std::move(r));
        });
        return;
    }
    const DeviceSpec* type = spec(model->type);
    if (type == nullptr) {
        e.status = {DeviceState::missing, "This version of Bitlody has no device of the type \"" + model->type + "\"."};
        return;
    }
    e.slot = std::make_shared<DeviceSlot>(*type, type->create());
    e.slot->processor().prepare(sampleRate_, kGrid);
    for (std::size_t i = 0; i < type->params.size(); ++i) {
        const auto value = model->params.find(type->params[i].id);
        e.slot->turnKnob(static_cast<int>(i), static_cast<float>(value != model->params.end() ? type->params[i].clamp(value->second) : type->params[i].def));
    }
    settle(*e.slot);
    e.latency = e.slot->latency();
    if (!model->state->is_null()) {
        e.status = {DeviceState::loading, {}};      // without its samples it would play something else for a moment
        load(e);
    }
}

// Lets a new device take its settings over, so that it knows its latency before the first block.
void DeviceRack::settle(DeviceSlot& slot) {
    slot.followKnobs([](int) { return false; });
    std::array<float, 16> l{}, r{};
    ProcessInfo info;
    info.frames = static_cast<int>(l.size());
    info.sampleRate = sampleRate_;
    info.offline = setup_.offline;
    noEvents_->clear();
    slot.processor().process(info, *noEvents_, l.data(), r.data());
    slot.processor().reset();
}

void DeviceRack::prepare(double sampleRate, int maxFrames) {
    background_->wait();        // a device must not be prepared while it loads something
    sampleRate_ = sampleRate;
    maxFrames_ = maxFrames;
    for (auto* list : {&entries_, &removed_}) {
        for (auto& [id, e] : *list) {
            if (!e.slot) continue;
            e.slot->processor().prepare(sampleRate, e.slot->plugin() ? maxFrames : kGrid);
            e.slot->forgetValues();
            if (!e.slot->plugin()) settle(*e.slot);
        }
    }
}

void DeviceRack::retryMissing(const std::function<bool(const PluginRef&)>& available) {
    for (auto& [id, e] : entries_) {
        if (!e.model->isPlugin() || e.slot || e.ticket != 0 || e.status.state != DeviceState::missing || !available(e.model->plugin)) continue;
        create(e, Cow<Device>(e.model));
        note(id);
    }
    if (!changed_.empty() && news) news();
}

void DeviceRack::clear() {
    entries_.clear();
    removed_.clear();
    changed_.clear();
    project_.reset();
}

std::vector<DeviceId> DeviceRack::poll() {
    for (auto& [id, e] : entries_) {
        if (!e.slot) continue;
        if (!e.slot->plugin()) {
            const std::lock_guard lock(e.loading->mutex);
            if (std::exchange(e.loading->finished, false)) {
                e.used = e.loading->used;
                e.status = e.loading->message.empty() ? DeviceStatus{} : DeviceStatus{DeviceState::missing, e.loading->message};
                note(id);
            }
        }
        if (const int latency = e.slot->latency(); latency != e.latency) {
            e.latency = latency;
            note(id);
        }
    }
    std::erase_if(removed_, [time = now()](const auto& item) { return time - item.second.removedAt > kKeepRemoved; });
    return std::exchange(changed_, {});
}

// --------------------------------------------------------------------------- state of built-in devices
void DeviceRack::load(Entry& e) {
    const auto loading = e.loading;
    {
        const std::lock_guard lock(loading->mutex);
        loading->project = project_;
        loading->state = e.model->state;
        if (std::exchange(loading->running, true)) return;      // the running job takes it when it gets there
    }
    background_->add([this, loading, slot = e.slot] {
        for (;;) {
            ProjectPtr project;
            Cow<Json> state;
            {
                const std::lock_guard lock(loading->mutex);
                project = std::exchange(loading->project, nullptr);
                state = loading->state;
                if (!project) {
                    loading->running = false;
                    break;
                }
            }
            std::string message;
            std::set<MediaId> used;
            DeviceHost host;
            host.loadMedia = [&](MediaId id) -> AudioDataPtr {
                used.insert(id);
                const Media* media = project->findMedia(id);
                return media && setup_.loadMedia ? setup_.loadMedia(*media) : nullptr;
            };
            host.loadFile = [&](const std::string& path) { return setup_.loadFile ? setup_.loadFile(path) : nullptr; };
            host.report = [&](const std::string& text) { if (message.empty()) message = text; };
            try {
                slot->processor().setState(*state, host);
            } catch (const std::exception& problem) {       // e.g. not enough memory for the samples
                message = std::string("The settings of the device could not be loaded: ") + problem.what();
            }
            const std::lock_guard lock(loading->mutex);
            loading->message = std::move(message);
            loading->used = std::move(used);
            loading->finished = true;
        }
        if (news) news();
    });
}

// ------------------------------------------------------------------------------------------ plug-ins
void DeviceRack::arrive(DeviceId device, std::uint64_t ticket, Result<std::unique_ptr<PluginProcessor>> result) {
    Entry* e = nullptr;
    for (auto* list : {&entries_, &removed_})
        if (const auto it = list->find(device); it != list->end() && it->second.ticket == ticket) e = &it->second;
    if (e == nullptr) return;       // the device was removed or replaced; the plug-in ends here
    e->ticket = 0;
    note(device);
    if (!result) {
        e->status = {result.error().code == "not_found" ? DeviceState::missing : DeviceState::failed, result.error().message};
        if (news) news();
        return;
    }
    auto plugin = std::move(*result);
    if (setup_.offline) plugin->setOffline(true);
    plugin->prepare(sampleRate_, maxFrames_);       // the settings may be others than when it was asked for
    if (e->model->pluginState->empty() && !setup_.offline) e->initialState = plugin->captureState();
    plugin->setState(*e->model->state, {});         // the side chain
    e->connections.push_back(plugin->edited.connect([this, device](int index) {
        const auto it = entries_.find(device);
        if (it == entries_.end() || !edited) return;        // its window may outlive the device by a moment
        // Many plug-ins announce changes of their own after loading a state. That was not the user.
        if (index < 0 && now() - it->second.restoredAt < kSettling) return;
        edited(device, index);
    }));
    e->connections.push_back(plugin->latencyChanged.connect([this] { if (news) news(); }));      // poll() looks at it
    e->slot = std::make_shared<DeviceSlot>(std::move(plugin));
    restore(*e);
    const Track* owner = nullptr;
    if (project_ && project_->findDevice(device, &owner)) anchorAutomated(*owner);
    if (setup_.offline) settle(*e->slot);
    e->latency = e->slot->latency();
    e->status = {};
    if (news) news();
}

// Gives the plug-in the state and the parameters of the model.
void DeviceRack::restore(Entry& e) {
    PluginProcessor& plugin = *e.slot->plugin();
    const bool isNew = e.states.empty();
    const std::string& state = e.model->pluginState->empty() ? e.initialState : *e.model->pluginState;
    if (!state.empty() && !(isNew && e.model->pluginState->empty())) plugin.restoreState(state);
    e.restoredAt = now();
    e.states = {e.model->pluginState.share()};
    e.values.clear();
    for (int i = 0; i < static_cast<int>(plugin.params().size()); ++i) e.values.push_back(static_cast<float>(plugin.paramValue(i)));
    e.base.clear();
    e.slot->forgetKnobs();
    applyOverrides(e);
}

// Device::params on top of the state. Parameters that are not in there any more get their old value back.
void DeviceRack::applyOverrides(Entry& e) {
    std::map<int, float> wanted;
    for (const auto& [id, value] : e.model->params)
        if (const int index = e.slot->paramIndex(id); index >= 0) wanted[index] = static_cast<float>(std::clamp(value, 0.0, 1.0));
    for (auto it = e.base.begin(); it != e.base.end();) {
        if (wanted.count(it->first) > 0) {
            ++it;
            continue;
        }
        e.values[static_cast<std::size_t>(it->first)] = it->second;
        e.slot->turnKnob(it->first, it->second);
        it = e.base.erase(it);
    }
    for (const auto& [index, value] : wanted) {
        float& current = e.values[static_cast<std::size_t>(index)];
        e.base.try_emplace(index, current);
        current = value;
        e.slot->turnKnob(index, value);
    }
}

// A parameter that is automated needs a value to return to when the automation ends. For built-in devices
// the model has one for every parameter.
void DeviceRack::anchorAutomated(const Track& track) {
    for (const auto& lane : track.automation) {
        const auto it = lane->target.device ? entries_.find(lane->target.device) : entries_.end();
        if (it == entries_.end() || !it->second.slot || !it->second.slot->plugin()) continue;
        const Entry& e = it->second;
        const int index = e.slot->paramIndex(lane->target.param);
        if (index >= 0 && std::isnan(e.slot->knobValue(index))) e.slot->turnKnob(index, e.values[static_cast<std::size_t>(index)]);
    }
}

void DeviceRack::updatePlugin(Entry& e, const Device& before) {
    if (!before.state.same(e.model->state)) e.slot->plugin()->setState(*e.model->state, {});
    const StatePtr state = e.model->pluginState.share();
    const bool known = std::any_of(e.states.begin(), e.states.end(), [&](const StatePtr& s) { return s == state || *s == *state; });
    if (known) applyOverrides(e);
    else restore(e);
}

std::optional<double> DeviceRack::takeEdit(DeviceId device, int index) {
    Entry& e = entries_.at(device);
    const auto value = static_cast<float>(e.slot->plugin()->paramValue(index));
    float& current = e.values[static_cast<std::size_t>(index)];
    if (value == current) return std::nullopt;
    e.base.try_emplace(index, current);
    current = value;
    e.slot->acceptKnob(index, value);
    return value;
}

std::unique_ptr<Cow<std::string>> DeviceRack::takeState(DeviceId device, bool replaces) {
    Entry& e = entries_.at(device);
    PluginProcessor& plugin = *e.slot->plugin();
    auto text = plugin.captureState();
    if (text.empty() || text == *e.model->pluginState) return nullptr;
    auto state = std::make_unique<Cow<std::string>>(std::move(text));
    if (replaces) {
        e.states.clear();
        e.base.clear();
        for (std::size_t i = 0; i < e.values.size(); ++i) {
            e.values[i] = static_cast<float>(plugin.paramValue(static_cast<int>(i)));
            if (!std::isnan(e.slot->knobValue(static_cast<int>(i)))) e.slot->acceptKnob(static_cast<int>(i), e.values[i]);
        }
    }
    e.states.push_back(state->share());
    if (e.states.size() > kMostStates) e.states.erase(e.states.begin());
    return state;
}

}  // namespace bitlody::engine
