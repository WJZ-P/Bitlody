#include "engine/graph/PlanBuilder.h"
#include "core/AudioTime.h"

#include <algorithm>
#include <cmath>

namespace bitlody::engine {

namespace {

// The clips (or lanes) of two states of a track are the same objects?
template <class T>
bool sameObjects(const std::vector<Cow<T>>& a, const std::vector<Cow<T>>& b) noexcept {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const Cow<T>& x, const Cow<T>& y) { return x.same(y); });
}

bool sameClip(const PlayClip& a, const PlayClip& b) noexcept {
    const ClipSource &x = a.source, &y = b.source;
    return a.start == b.start && a.end == b.end && a.startTick == b.startTick && a.endTick == b.endTick && a.gain == b.gain && a.fadeIn == b.fadeIn && a.fadeOut == b.fadeOut
        && a.timing == b.timing && a.period == b.period && a.origin == b.origin && a.warp == b.warp
        && a.softIn == b.softIn && a.softOut == b.softOut && x.audio == y.audio && x.position == y.position && x.step == y.step && x.followsTempo == y.followsTempo && x.perTick == y.perTick;
}

std::shared_ptr<const ClipTimeline> compileClips(const Track& track, const std::shared_ptr<const SongTime>& clock, const PlanBuilder::Request& request, bool& complete) {
    const SongTime& time = *clock;
    auto out = std::make_shared<ClipTimeline>();
    complete = true;
    for (const auto& ref : track.clips) {
        const Clip& clip = *ref;
        if (clip.muted || clip.type != ClipType::audio || !request.clipSource) continue;
        PlayClip p;
        if (mappedAudio(clip)) {
            // Prepare just one pass. A cut inside a pass retains the original file position.
            Clip basis = clip;
            basis.start -= clip.offset;
            basis.length = clip.loop ? clip.loopLength : clip.offset + clip.length;
            p.timing = clock;
            p.period = clip.loop ? clip.loopLength : 0;
            p.origin = static_cast<double>(basis.start);
            p.originSeconds = time.map.ticksToSeconds(p.origin);
            p.warp = clip.audio.warp;
            p.source = request.clipSource(basis, time);
        } else {
            p.source = request.clipSource(clip, time);
        }
        if (!p.source.audio || p.source.provisional) complete = false;
        if (!p.source.audio) continue;
        p.startTick = static_cast<double>(clip.start);
        p.endTick = static_cast<double>(clip.end());
        p.start = time.frameAt(p.startTick);
        p.end = time.frameAt(p.endTick);
        p.gain = static_cast<float>(dbToGain(clip.audio.gainDb));
        if (clip.audio.fadeIn > 0) p.fadeIn = time.frameAt(static_cast<double>(clip.start + clip.audio.fadeIn)) - p.start;
        if (clip.audio.fadeOut > 0) p.fadeOut = p.end - time.frameAt(static_cast<double>(clip.end() - clip.audio.fadeOut));
        if (p.end > p.start) out->clips.push_back(std::move(p));
    }
    if (out->clips.empty()) return nullptr;
    out->finish(time.sampleRate);
    return out;
}

// "sidechain" in the state of a device is the id of a track ("t3"), or its name.
int sidechainNode(const Device& device, const Project& project) {
    if (!device.state->is_object()) return -1;
    const auto it = device.state->find("sidechain");
    if (it == device.state->end() || !it->is_string()) return -1;
    const auto text = it->get<std::string>();
    if (const auto id = TrackId::parse(text))
        if (const int i = project.trackIndex(*id); i >= 0) return i;
    for (std::size_t i = 0; i < project.tracks.size(); ++i)
        if (!text.empty() && project.tracks[i]->name == text) return static_cast<int>(i);
    return -1;
}

int orderOf(DeviceKind kind) noexcept { return kind == DeviceKind::noteEffect ? 0 : kind == DeviceKind::instrument ? 1 : 2; }

constexpr double kSleepAfter = 3.0;             // seconds of silence, on top of the tails the devices report
constexpr double kEndlessTail = 60.0;           // longer tails than this are taken as "never ends"

}  // namespace

// One build. A node is a track by its place in the project; the master comes last.
struct PlanBuilder::Work {
    struct Send { int to; const bitlody::Send* model; };
    struct Input { int from; std::size_t output; };

    Work(const Request& r) : request(r), project(r.project), count(static_cast<int>(r.project.tracks.size()) + 1), master(count - 1) {
        const auto n = static_cast<std::size_t>(count);
        parent.assign(n, -1);
        feeds.resize(n);
        sends.resize(n);
        inputs.resize(n);
        sidechains.resize(n);
        soloed.assign(n, false);
        latency.assign(n, 0);
        place.assign(n, -1);
    }

    const Cow<Track>& ref(int node) const { return node == master ? project.master : project.tracks[static_cast<std::size_t>(node)]; }
    const Track& track(int node) const { return *ref(node); }
    static std::size_t at(int node) noexcept { return static_cast<std::size_t>(node); }

    bool reaches(int from, int to) const {
        std::vector<bool> seen(at(count), false);
        std::vector<int> open{from};
        while (!open.empty()) {
            const int node = open.back();
            open.pop_back();
            if (node == to) return true;
            if (seen[at(node)]) continue;
            seen[at(node)] = true;
            open.insert(open.end(), feeds[at(node)].begin(), feeds[at(node)].end());
        }
        return false;
    }

    // Connects everything, leaving out what would feed back into itself.
    void connect() {
        for (int i = 0; i < master; ++i) {
            const int group = project.trackIndex(track(i).parent);
            parent[at(i)] = group >= 0 && !reaches(group, i) ? group : master;
            feeds[at(i)].push_back(parent[at(i)]);
        }
        for (int i = 0; i < master; ++i) {
            for (const auto& send : track(i).sends) {
                const int to = project.trackIndex(send.target);
                if (to < 0) continue;
                if (reaches(to, i)) {
                    warnings.push_back("The send from \"" + track(i).name + "\" to \"" + track(to).name + "\" was left out because it would feed back into itself.");
                    warningsZh.push_back("从“" + track(i).name + "”到“" + track(to).name + "”的发送会形成反馈回路，已忽略。");
                    continue;
                }
                feeds[at(i)].push_back(to);
                sends[at(i)].push_back({to, &send});
            }
        }
        for (int i = 0; i < count; ++i) {
            for (const auto& device : track(i).devices) {
                const int from = device->enabled ? sidechainNode(*device, project) : -1;
                if (from < 0) continue;
                if (reaches(i, from)) {
                    warnings.push_back("\"" + device->name + "\" on \"" + track(i).name + "\" cannot listen to \"" + track(from).name + "\" because that would feed back into itself.");
                    warningsZh.push_back("“" + track(i).name + "”上的“" + device->name + "”不能用“" + track(from).name + "”做侧链，会形成反馈回路。");
                    continue;
                }
                feeds[at(from)].push_back(i);
                sidechains[at(i)][device->id] = from;
            }
        }
        for (int i = 0; i < count; ++i) {
            if (i != master) inputs[at(parent[at(i)])].push_back({i, 0});
            for (std::size_t k = 0; k < sends[at(i)].size(); ++k) inputs[at(sends[at(i)][k].to)].push_back({i, k + 1});
        }
    }

    // Sources before destinations; otherwise the order of the project.
    void sort() {
        std::vector<int> waits(at(count), 0);
        for (const auto& list : feeds)
            for (const int to : list) ++waits[at(to)];
        std::vector<int> open;
        for (int i = count; i-- > 0;)
            if (waits[at(i)] == 0) open.push_back(i);
        while (!open.empty()) {
            const int node = open.back();
            open.pop_back();
            order.push_back(node);
            for (const int to : feeds[at(node)])
                if (--waits[at(to)] == 0) open.push_back(to);
        }
    }

    bool selected(int node) const { return std::find(request.only->begin(), request.only->end(), track(node).id) != request.only->end(); }

    void solo() {
        for (int i = 0; i < master; ++i) soloed[at(i)] = request.only != nullptr ? selected(i) : track(i).solo;
        anySolo = request.only != nullptr || std::find(soloed.begin(), soloed.end(), true) != soloed.end();
        // Everything inside a soloed group is heard.
        for (int i = 0; i < master; ++i)
            for (int up = parent[at(i)]; up != master && !soloed[at(i)]; up = parent[at(up)]) soloed[at(i)] = soloed[at(up)];
    }
    // Groups and returns only pass on what others send them, so a solo elsewhere leaves them open.
    bool heard(int node) const { return !anySolo || soloed[at(node)] || node == master || track(node).type == TrackType::group || track(node).type == TrackType::fxReturn; }

    bool muted(int node) const {
        if (!track(node).mute) return false;
        if (request.only == nullptr || node == master) return true;
        // Whoever asks for a track by name wants to hear it, also when it or its group is muted.
        for (int i = 0; i < master; ++i)
            for (int up = i; soloed[at(i)] && up != master; up = parent[at(up)])
                if (up == node) return false;
        return true;
    }
    bool mutedAbove(int node) const {
        if (node == master) return false;
        for (int up = parent[at(node)]; up != master; up = parent[at(up)])
            if (muted(up)) return true;
        return false;
    }
    bool sendHeard(int from, int to) const { return (heard(from) || soloed[at(to)]) && !mutedAbove(from); }

    // Marks the tracks that contribute something audible, directly or as a sidechain.
    std::vector<bool> neededNodes() const {
        std::vector<bool> needed(at(count), false);
        needed[at(master)] = true;
        // A mute that is automated may be lifted later in the song.
        const auto silent = [&](int node) {
            const auto& lanes = track(node).automation;
            return muted(node) && std::none_of(lanes.begin(), lanes.end(), [](const auto& l) { return l->enabled && !l->points.empty() && !l->target.device && l->target.param == "mute"; });
        };
        for (auto i = order.rbegin(); i != order.rend(); ++i) {
            const int node = *i;
            if (!needed[at(node)] && !silent(node)) {
                needed[at(node)] = heard(node) && needed[at(parent[at(node)])];
                for (const auto& s : sends[at(node)]) needed[at(node)] = needed[at(node)] || (s.model->enabled && sendHeard(node, s.to) && needed[at(s.to)]);
            }
            if (!needed[at(node)]) continue;
            for (const auto& [device, from] : sidechains[at(node)]) needed[at(from)] = true;
        }
        return needed;
    }

    const Request& request;
    const Project& project;
    const int count, master;
    std::vector<int> parent, order;
    std::vector<std::vector<int>> feeds;                // where the sound of a node goes, sidechains included
    std::vector<std::vector<Send>> sends;
    std::vector<std::vector<Input>> inputs;
    std::vector<std::map<DeviceId, int>> sidechains;    // by listening node
    std::vector<bool> soloed;
    bool anySolo = false;
    std::vector<int> latency;                           // of the sound that leaves a node
    std::vector<int> place;                             // index in Plan::tracks, -1 = left out
    std::vector<std::string> warnings, warningsZh;
};

// ------------------------------------------------------------------------------- compiled parts
void PlanBuilder::updateTime(const Project& project, double sampleRate) {
    const auto sameTempo = [](const TempoPoint& a, const TempoPoint& b) { return a.pos == b.pos && a.bpm == b.bpm && a.ramp == b.ramp; };
    const auto sameMeter = [](const Meter& a, const Meter& b) { return a.pos == b.pos && a.num == b.num && a.den == b.den; };
    if (time_ && time_->sampleRate == sampleRate && std::equal(tempo_.begin(), tempo_.end(), project.tempo.begin(), project.tempo.end(), sameTempo)
        && std::equal(meters_.begin(), meters_.end(), project.meters.begin(), project.meters.end(), sameMeter)) return;
    time_ = std::make_shared<const SongTime>(project, sampleRate);
    tempo_ = project.tempo;
    meters_ = project.meters;
}

PlanBuilder::CompiledTrack& PlanBuilder::compile(const Cow<Track>& ref, const Request& request) {
    const Track& track = *ref;
    CompiledTrack& c = tracks_[track.id];
    const bool isNew = !c.state;
    if (isNew) c.state = std::make_shared<TrackState>(track.id);
    const bool sameClips = !isNew && c.time == time_ && (c.source.same(ref) || sameObjects(c.source->clips, track.clips));
    if (!sameClips || c.swing != request.project.swing) c.notes = compileNotes(track, *time_, request.project.swing);
    if (!sameClips || !c.clipsComplete) {
        auto clips = compileClips(track, time_, request, c.clipsComplete);
        // The same content keeps the same object, so that the player does not see a change.
        if (!(clips && c.clips && std::equal(clips->clips.begin(), clips->clips.end(), c.clips->clips.begin(), c.clips->clips.end(), sameClip))) c.clips = std::move(clips);
    }
    c.source = ref;
    c.time = time_;
    c.swing = request.project.swing;
    c.used = true;
    return c;
}

CurvePtr PlanBuilder::curve(const Cow<AutomationLane>& lane, const ParamSpec& spec) {
    CompiledCurve& c = curves_[lane->id];
    c.used = true;
    if (c.curve && c.spec == &spec && c.source.same(lane)) return c.curve;
    auto next = std::make_shared<Curve>();
    next->spec = &spec;
    next->points = lane->points;
    for (auto& p : next->points) p.value = spec.toNormal(p.value);
    c.source = lane;
    c.spec = &spec;
    c.curve = std::move(next);
    return c.curve;
}

DelayPlan PlanBuilder::delay(Line& line, int frames) {
    if (frames > 0 && (!line.line || line.line->longestDelay() < frames)) line.line = std::make_shared<CompDelay>(frames);
    return {line.line, frames};
}

// ----------------------------------------------------------------------------------------- build
void PlanBuilder::addDevices(Work& work, int node, TrackPlan& plan) {
    const Track& track = work.track(node);
    struct Item { const Device* model; std::shared_ptr<DeviceSlot> slot; };
    std::vector<Item> chain;
    for (const auto& device : track.devices)
        if (auto slot = work.request.device ? work.request.device(device->id) : nullptr) chain.push_back({&*device, std::move(slot)});
    std::stable_sort(chain.begin(), chain.end(), [](const Item& a, const Item& b) { return orderOf(a.slot->kind()) < orderOf(b.slot->kind()); });

    int events = 0;                                     // latency of the notes, from note effects
    double tail = 0.0;
    for (auto& item : chain) {
        DevicePlan d;
        d.enabled = item.model->enabled;
        DeviceLines& lines = devices_[item.model->id];
        lines.used = true;
        const int own = item.slot->latency();
        if (item.slot->kind() == DeviceKind::noteEffect) {
            d.arrival = events;
            if (d.enabled) events += own;
        } else if (item.slot->kind() == DeviceKind::instrument) {
            // What is there already waits until the instrument has caught up.
            d.arrival = events;
            const int ready = d.enabled ? events + own : 0;
            d.main = delay(lines.main, std::max(0, ready - plan.latency));
            plan.latency = std::max(plan.latency, ready);
        } else {
            int from = -1;
            if (const auto s = work.sidechains[Work::at(node)].find(item.model->id); d.enabled && s != work.sidechains[Work::at(node)].end()) from = s->second;
            const int side = from >= 0 ? work.latency[Work::at(from)] : 0;
            d.main = delay(lines.main, std::max(0, side - plan.latency));
            plan.latency = std::max(plan.latency, side);
            if (from >= 0) {
                d.sidechain = work.place[Work::at(from)];
                d.side = lines.buffer;
                d.sideDelay = delay(lines.side, plan.latency - side);
            }
            d.arrival = plan.latency;
            if (d.enabled) plan.latency += own;
        }
        if (d.enabled) {
            // A plug-in may begin to sound at any time: it has a keyboard in its window, or a sequencer inside.
            const double seconds = item.slot->plugin() == nullptr ? item.slot->processor().tailSeconds() : kEndlessTail;
            tail = seconds < kEndlessTail && tail >= 0.0 ? tail + std::max(0.0, seconds) : -1.0;
        }
        for (const auto& lane : track.automation) {
            if (!lane->enabled || lane->points.empty() || lane->target.device != item.model->id) continue;
            const int index = item.slot->paramIndex(lane->target.param);
            if (index >= 0) d.automation.push_back({index, curve(lane, item.slot->params()[static_cast<std::size_t>(index)])});
        }
        d.slot = std::move(item.slot);
        plan.devices.push_back(std::move(d));
    }
    plan.tailFrames = tail < 0.0 ? -1 : static_cast<std::int64_t>((tail + kSleepAfter) * time_->sampleRate) + plan.latency;
}

std::unique_ptr<const Plan> PlanBuilder::build(const Request& request) {
    const Project& project = request.project;
    updateTime(project, request.sampleRate);
    for (auto& [key, item] : tracks_) item.used = false;
    for (auto& [key, item] : edges_) item.used = false;
    for (auto& [key, item] : devices_) item.used = false;
    for (auto& [key, item] : curves_) item.used = false;

    Work work(request);
    work.connect();
    work.sort();
    work.solo();
    const auto needed = request.prune ? work.neededNodes() : std::vector<bool>(Work::at(work.count), true);

    auto plan = std::make_unique<Plan>();
    plan->time = time_;
    plan->serial = ++serial_;
    plan->chaseNotes = request.chaseNotes;
    plan->warnings = std::move(work.warnings);
    plan->warningsZh = std::move(work.warningsZh);
    if (request.loop && project.loop.enabled) {
        plan->loop.start = time_->frameAt(static_cast<double>(project.loop.start));
        plan->loop.end = time_->frameAt(static_cast<double>(project.loop.end));
        plan->loop.enabled = plan->loop.end - plan->loop.start >= kGrid;
        plan->loopStart = ticksToBeats(project.loop.start);
        plan->loopEnd = ticksToBeats(project.loop.end);
    }

    std::vector<std::vector<Edge*>> outgoing(Work::at(work.count));
    for (const int node : work.order) {
        if (!needed[Work::at(node)]) continue;
        const Track& track = work.track(node);
        TrackPlan t;
        const CompiledTrack& compiled = compile(work.ref(node), request);
        t.state = compiled.state;
        t.notes = compiled.notes;
        t.clips = compiled.clips;

        // What arrives: everything waits for the slowest.
        for (const auto& in : work.inputs[Work::at(node)])
            if (work.place[Work::at(in.from)] >= 0) t.latency = std::max(t.latency, work.latency[Work::at(in.from)]);
        for (const auto& in : work.inputs[Work::at(node)]) {
            if (work.place[Work::at(in.from)] < 0) continue;
            Edge& edge = *outgoing[Work::at(in.from)][in.output];
            t.inputs.push_back({work.place[Work::at(in.from)], edge.state, delay(edge.delay, t.latency - work.latency[Work::at(in.from)])});
        }
        if (node == work.master) plan->masterArrival = t.latency;
        addDevices(work, node, t);

        // What leaves.
        const auto connect = [&](TrackId to) -> Edge& {
            for (int k = 0;; ++k) {
                Edge& edge = edges_[{track.id, to, k}];
                if (edge.used) continue;        // a second send to the same return
                edge.used = true;
                outgoing[Work::at(node)].push_back(&edge);
                return edge;
            }
        };
        OutputPlan main;
        main.edge = connect(node == work.master ? TrackId{} : work.track(work.parent[Work::at(node)]).id).state;
        main.audible = work.heard(node);
        t.outputs.push_back(std::move(main));
        for (const auto& send : work.sends[Work::at(node)]) {
            OutputPlan o;
            o.edge = connect(send.model->target).state;
            o.postFader = !send.model->preFader;
            o.audible = send.model->enabled && work.sendHeard(node, send.to);
            o.level = static_cast<float>(dbToGain(send.model->levelDb));
            t.outputs.push_back(std::move(o));
        }

        t.volume = static_cast<float>(dbToGain(track.volumeDb));
        t.pan = static_cast<float>(track.pan);
        t.muted = work.muted(node);
        for (const auto& lane : track.automation) {
            const ParamSpec* spec = lane->enabled && !lane->points.empty() && !lane->target.device ? mixerParam(lane->target.param) : nullptr;
            if (spec == nullptr) continue;
            const std::string& param = lane->target.param;
            if (param == "volume") t.volumeCurve = curve(lane, *spec);
            else if (param == "pan") t.panCurve = curve(lane, *spec);
            else if (param == "mute") t.muteCurve = curve(lane, *spec);
            else for (std::size_t k = 0; k < work.sends[Work::at(node)].size(); ++k)
                if (param == "send:" + work.sends[Work::at(node)][k].model->target.str()) t.outputs[k + 1].levelCurve = curve(lane, *spec);
        }

        t.live.track = track.id.value;
        if (request.midiInput && node != work.master) {
            t.live.armed = track.armed && track.type == TrackType::instrument;
            t.live.channel = track.midiChannel;
            t.live.device = track.midiInput.empty() ? LiveRouting::kAnyDevice : request.midiInput(track.midiInput);
            const bool listen = track.monitor == MonitorMode::on || (track.monitor == MonitorMode::automatic && track.armed);
            if (track.type == TrackType::audio && listen) {
                t.monitorChannel = track.audioInput;
                t.monitorStereo = track.audioStereo;
                t.monitorAlways = track.monitor == MonitorMode::on;
            }
        }
        work.latency[Work::at(node)] = t.latency;
        work.place[Work::at(node)] = static_cast<int>(plan->tracks.size());
        plan->tracks.push_back(std::move(t));
    }
    plan->latency = plan->tracks.back().latency;

    plan->nodes.resize(plan->tracks.size());
    for (std::size_t i = 0; i < plan->tracks.size(); ++i) {
        const auto wait = [&](int from) {
            plan->nodes[Work::at(from)].unlocks.push_back(static_cast<int>(i));
            ++plan->nodes[i].waitsFor;
        };
        for (const auto& in : plan->tracks[i].inputs) wait(in.from);
        for (const auto& d : plan->tracks[i].devices)
            if (d.sidechain >= 0) wait(d.sidechain);
    }
    for (std::size_t i = 0; i < plan->nodes.size(); ++i)
        if (plan->nodes[i].waitsFor == 0) plan->ready.push_back(static_cast<int>(i));
    std::stable_sort(plan->ready.begin(), plan->ready.end(), [&](int a, int b) { return plan->tracks[Work::at(a)].state->cost.load() > plan->tracks[Work::at(b)].state->cost.load(); });

    std::erase_if(tracks_, [](const auto& item) { return !item.second.used; });
    std::erase_if(edges_, [](const auto& item) { return !item.second.used; });
    std::erase_if(devices_, [](const auto& item) { return !item.second.used; });
    std::erase_if(curves_, [](const auto& item) { return !item.second.used; });
    return plan;
}

std::shared_ptr<TrackState> PlanBuilder::state(TrackId track) const {
    const auto it = tracks_.find(track);
    return it == tracks_.end() ? nullptr : it->second.state;
}

void PlanBuilder::clear() {
    tracks_.clear();
    edges_.clear();
    devices_.clear();
    curves_.clear();
    time_.reset();
}

}  // namespace bitlody::engine
