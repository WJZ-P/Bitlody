#include "engine/graph/Graph.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace bitlody::engine {

namespace {

constexpr int kSwitchFade = 480;            // frames in which a device is faded in or out
constexpr int kInputFade = 256;             // the same for an audio input
constexpr double kKnobGlide = 0.01;         // seconds in which faders and pans follow the mouse
constexpr float kFault = 1.0e5f;            // +100 dBFS: a device that is this loud has gone wrong

alignas(16) const std::array<float, kMaxBlock> kSilence{};

bool isOff(const DeviceSlot& slot) noexcept { return slot.presence.target() == 0.0f && !slot.presence.moving(); }

// Moves a path over to the delay line and delay of a new plan. sounding: the change must not be heard.
void adoptDelay(CompDelay*& active, const DelayPlan& next, bool sounding) noexcept {
    CompDelay* line = next.line.get();
    if (line != nullptr) {
        if (active != nullptr && active != line) line->continueFrom(*active);
        line->setDelay(next.frames, sounding);
    }
    active = line;
}

// The same for a device that was not on this track before: what is still in the line came from elsewhere.
void startDelay(CompDelay*& active, const DelayPlan& next, bool sounding) noexcept {
    active = nullptr;
    if (next.line && sounding) next.line->restart();
    else if (next.line) next.line->clear();
}

const DevicePlan* findDevice(const TrackPlan* plan, const DeviceSlot& slot) noexcept {
    if (plan != nullptr)
        for (const DevicePlan& d : plan->devices)
            if (d.slot.get() == &slot) return &d;
    return nullptr;
}

bool sameAutomation(const std::vector<AutomatedParam>& a, const std::vector<AutomatedParam>& b) noexcept {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const auto& x, const auto& y) { return x.index == y.index && x.curve.get() == y.curve.get(); });
}

// The same note effects at work, in the same order?
bool sameNoteEffects(const TrackPlan& a, const TrackPlan& b) noexcept {
    const auto skip = [](auto& it, const auto& end) { while (it != end && !(it->enabled && it->slot->kind() == DeviceKind::noteEffect)) ++it; };
    for (auto i = a.devices.begin(), j = b.devices.begin();; ++i, ++j) {
        skip(i, a.devices.end());
        skip(j, b.devices.end());
        if (i == a.devices.end() || j == b.devices.end()) return i == a.devices.end() && j == b.devices.end();
        if (i->slot.get() != j->slot.get()) return false;
    }
}

bool sameStrip(const TrackPlan& a, const TrackPlan& b) noexcept {
    if (a.volume != b.volume || a.pan != b.pan || a.muted != b.muted || a.latency != b.latency) return false;
    if (a.volumeCurve.get() != b.volumeCurve.get() || a.panCurve.get() != b.panCurve.get() || a.muteCurve.get() != b.muteCurve.get()) return false;
    return std::equal(a.outputs.begin(), a.outputs.end(), b.outputs.begin(), b.outputs.end(), [](const OutputPlan& x, const OutputPlan& y) {
        return x.edge.get() == y.edge.get() && x.postFader == y.postFader && x.audible == y.audible && x.level == y.level && x.levelCurve.get() == y.levelCurve.get();
    });
}

}  // namespace

LevelMeter::Ballistics::Ballistics(int frames, double sampleRate) noexcept
    : fall(static_cast<float>(std::pow(10.0, -24.0 / 20.0 * frames / sampleRate))), keep(static_cast<float>(std::exp(-frames / (0.3 * sampleRate)))) {}

void LevelMeter::feed(const float* l, const float* r, int frames, const Ballistics& b) noexcept {
    const auto update = [&](std::atomic<float>& peak, std::atomic<float>& rms, const float* x) {
        const float top = x != nullptr ? peakOf(x, frames) : 0.0f, mean = x != nullptr ? energyOf(x, frames) / static_cast<float>(frames) : 0.0f;
        const float fallen = peak.load(std::memory_order_relaxed) * b.fall, old = rms.load(std::memory_order_relaxed);
        const float square = old * old * b.keep + mean * (1.0f - b.keep);
        peak.store(std::max(top, fallen > 1.0e-6f ? fallen : 0.0f), std::memory_order_relaxed);
        rms.store(square > 1.0e-12f ? std::sqrt(square) : 0.0f, std::memory_order_relaxed);
    };
    update(peakL_, rmsL_, l);
    update(peakR_, rmsR_, r);
}

struct Graph::Scratch {
    std::array<EventBuffer, 3> buffers;
    EventBuffer* events = &buffers[0];      // of the segment
    EventBuffer* part = &buffers[1];        // of one slice
    EventBuffer* next = &buffers[2];        // what a note effect made of them
    alignas(16) std::array<float, kMaxBlock> a{}, b{};
};

Graph::Graph() : outL_(kMaxBlock, 0.0f), outR_(kMaxBlock, 0.0f) {
    for (int i = 0; i <= Workers::kMaxThreads; ++i) scratch_.push_back(std::make_unique<Scratch>());
}
Graph::~Graph() = default;

// ------------------------------------------------------------------------------------- new plans
void Graph::adopt(const Plan& next, const Plan* before, Transport& transport) noexcept {
    const SongTime* timeBefore = before != nullptr ? before->time.get() : nullptr;
    transport.adopt(*next.time, next.loop);
    for (const TrackPlan& t : next.tracks) {
        TrackState& s = *t.state;
        const TrackPlan* old = s.plan;
        if (old == nullptr || old->notes.get() != t.notes.get()) s.notes.adopt(t.notes.get(), transport.song());
        if (old != nullptr && old->clips.get() != t.clips.get()) s.clips.adopt(old->clips.get(), *timeBefore, transport.song());
        adoptDevices(t, old, next);
        for (const InputPlan& in : t.inputs) {
            adoptDelay(in.edge->line, in.delay, in.edge->quiet < in.delay.frames);
            in.edge->serial = next.serial;
        }
        if (old != nullptr && (old->monitorChannel != t.monitorChannel || old->monitorStereo != t.monitorStereo)) {
            if (!s.asleep) s.splice.arm();
            s.input.snap(0.0f);
        }
        if (old == nullptr || !sameStrip(*old, t)) s.refresh = true;
        if (old != nullptr && old->outputs.front().edge.get() != t.outputs.front().edge.get()) {
            // Into or out of a group: the sound goes on at its level, instead of fading in.
            EdgeState& edge = *t.outputs.front().edge;
            edge.left = old->outputs.front().edge->left;
            edge.right = old->outputs.front().edge->right;
            edge.moved = !s.asleep;
        }
        s.plan = &t;
    }
    if (before == nullptr) return;
    // What does not arrive any more, because a track or a send was removed or moved, is faded out where it was heard.
    for (const TrackPlan& t : before->tracks) {
        if (t.state->plan == &t) continue;      // removed as well
        for (const InputPlan& in : t.inputs)
            if (in.edge->serial != next.serial && (in.edge->lastL != 0.0f || in.edge->lastR != 0.0f)) t.state->arrivals.add(in.edge->lastL, in.edge->lastR);
    }
    if (before->tracks.back().state.get() != next.tracks.back().state.get()) output_.finish();      // another song
    for (const TrackPlan& t : before->tracks)
        if (t.state->plan == &t) t.state->plan = nullptr;
}

void Graph::adoptDevices(const TrackPlan& next, const TrackPlan* old, const Plan& plan) noexcept {
    TrackState& s = *next.state;
    if (old != nullptr && !s.asleep) {
        // Devices that stay in their order go on undisturbed. Anything else makes the signal jump.
        auto o = old->devices.begin();
        bool jump = false;
        for (const DevicePlan& d : next.devices) {
            if (findDevice(old, *d.slot) == nullptr) continue;      // new here, it fades in by itself
            while (o != old->devices.end() && o->slot.get() != d.slot.get()) jump |= !isOff(*(o++)->slot);
            if (o == old->devices.end()) jump = true;
            else ++o;
        }
        while (o != old->devices.end()) jump |= !isOff(*(o++)->slot);
        if (jump) s.splice.arm();

        if (!sameNoteEffects(*old, next)) s.cut = TrackState::Cut::notes;
    }
    for (const DevicePlan& d : next.devices) {
        DeviceSlot& slot = *d.slot;
        const DevicePlan* before = findDevice(old, slot);
        const bool sideSounding = d.sidechain >= 0 && !plan.tracks[static_cast<std::size_t>(d.sidechain)].state->asleep;
        if (before == nullptr) {
            // New, moved here from another track, or brought back by undo. What it did there is over.
            if (slot.started) slot.processor().reset();
            slot.started = true;
            slot.presence.snap(0.0f);
            startDelay(slot.mainLine, d.main, !s.asleep);
            startDelay(slot.sideLine, d.sideDelay, sideSounding);
        }
        const float target = d.enabled ? 1.0f : 0.0f;
        if (slot.kind() == DeviceKind::noteEffect) {
            // Notes cannot be faded. What the effect had started is released by Cut::notes.
            if (slot.presence.target() != target) slot.processor().reset();
            slot.presence.snap(target);
        } else {
            if (before == nullptr && s.asleep) slot.presence.snap(target);
            else if (before != nullptr && d.enabled && isOff(slot)) slot.processor().reset();   // forget what sounded when it was switched off
            slot.presence.glide(target, kSwitchFade);
        }
        adoptDelay(slot.mainLine, d.main, !s.asleep);
        adoptDelay(slot.sideLine, d.sideDelay, sideSounding);
        if (before == nullptr || !sameAutomation(before->automation, d.automation)) {
            slot.resendKnobs();                 // knobs take over again where a lane was removed
            s.refresh = true;
        }
    }
}

void Graph::silence(const Plan& plan) noexcept {
    for (const TrackPlan& t : plan.tracks) {
        TrackState& s = *t.state;
        s.notes.forget();
        s.clips.forget();
        s.arrivals.reset();
        s.splice.reset();
        s.cut = TrackState::Cut::sound;
        for (const DevicePlan& d : t.devices) {
            d.slot->processor().reset();
            if (d.main.line) d.main.line->clear();
            if (d.sideDelay.line) d.sideDelay.line->clear();
        }
        for (const InputPlan& in : t.inputs)
            if (in.delay.line) in.delay.line->clear();
    }
    output_.reset();
}

// --------------------------------------------------------------------------------------- running
void Graph::run(const Plan& plan, const Block& block, const Io& io, Workers& workers, Threads threads) noexcept {
    plan_ = &plan;
    block_ = &block;
    io_ = &io;
    ballistics_ = LevelMeter::Ballistics(block.frames, block.sampleRate);
    const int count = static_cast<int>(plan.tracks.size());
    const bool possible = workers.threads() > 0 && count > 2 && count <= Workers::kMaxNodes;
    if (threads == Threads::automatic) {
        // Waking other cores costs time and power: only when one core is noticeably busy.
        float load = 0.0f;
        for (const TrackPlan& t : plan.tracks) load += t.state->cost.load(std::memory_order_relaxed);
        parallel_ = load > (parallel_ ? 0.08f : 0.15f);
    }
    if (possible && (threads == Threads::all || (threads == Threads::automatic && parallel_))) {
        workers.run(plan.nodes, plan.ready, [](void* self, int node, int thread) noexcept {
            auto& graph = *static_cast<Graph*>(self);
            graph.runTrack(node, *graph.scratch_[static_cast<std::size_t>(thread)]);
        }, this);
    } else {
        for (int i = 0; i < count; ++i) runTrack(i, *scratch_[0]);
    }

    const EdgeState& master = *plan.tracks.back().outputs.front().edge;
    copyAudio(master.silent ? kSilence.data() : master.l.data(), outL_.data(), block.frames);
    copyAudio(master.silent ? kSilence.data() : master.r.data(), outR_.data(), block.frames);
    output_.process(outL_.data(), outR_.data(), block.frames);
}

void Graph::runTrack(int index, Scratch& x) noexcept {
    const auto began = juce::Time::getHighResolutionTicks();
    const TrackPlan& t = plan_->tracks[static_cast<std::size_t>(index)];
    TrackState& s = *t.state;
    const int frames = block_->frames;
    float* l = s.l.data();
    float* r = s.r.data();

    for (const DevicePlan& d : t.devices) d.slot->followKnobs([&d](int i) { return d.automates(i); });
    readSidechains(t);      // also while asleep, so that the delay lines hold the right moment when the track wakes up
    const bool fed = mixInputs(t, s, x), work = fed || hasWork(t, s) || hearsSidechain(t);
    if (s.asleep && !work && t.tailFrames >= 0) {
        // Keep the knobs moving with the automation for everybody who looks at them.
        const Segment& first = block_->segments[0];
        for (const DevicePlan& d : t.devices)
            if (!d.automation.empty()) automate(d, tickAt(first, block_->slices[0], d.arrival));
        s.silent = true;
        finishOutputs(t, s);
        s.cost.store(s.cost.load(std::memory_order_relaxed) * 0.9f, std::memory_order_relaxed);
        return;
    }
    if (s.asleep) {
        // Built-in devices start from a defined state, so that the same music sounds the same each time.
        s.asleep = false;
        s.refresh = s.snap = true;
        if (!fed) {
            clearAudio(l, frames);
            clearAudio(r, frames);
        }
        s.notes.resendControls();
        for (const DevicePlan& d : t.devices) {
            automate(d, tickAt(block_->segments[0], block_->slices[0], d.arrival));
            if (d.slot->plugin() == nullptr) d.slot->processor().reset();
        }
    }

    s.silent = false;
    for (int i = 0; i < block_->segmentCount; ++i) runSegment(t, s, block_->segments[static_cast<std::size_t>(i)], x);

    const bool quiet = !work && std::max(peakOf(l, frames), peakOf(r, frames)) < kQuiet;
    s.quiet = quiet ? s.quiet + frames : 0;
    s.asleep = t.tailFrames >= 0 && s.quiet > t.tailFrames && s.notes.idle() && s.clips.idle();
    finishOutputs(t, s);

    const double seconds = juce::Time::highResolutionTicksToSeconds(juce::Time::getHighResolutionTicks() - began);
    const auto cost = static_cast<float>(seconds * block_->sampleRate / frames);
    s.cost.store(s.cost.load(std::memory_order_relaxed) * 0.95f + cost * 0.05f, std::memory_order_relaxed);
}

// Returns whether anything arrived. The buffers of a sleeping track are only touched in that case.
bool Graph::mixInputs(const TrackPlan& t, TrackState& s, Scratch& x) noexcept {
    const int frames = block_->frames;
    bool any = false;
    const auto clear = [&] {
        clearAudio(s.l.data(), frames);
        clearAudio(s.r.data(), frames);
    };
    if (!s.asleep) clear();
    const bool toStems = io_->stems != nullptr && &t == &plan_->tracks.back();
    for (std::size_t i = 0; i < t.inputs.size(); ++i) {
        const InputPlan& in = t.inputs[i];
        EdgeState& e = *in.edge;
        CompDelay* line = in.delay.line.get();
        if (e.silent && (line == nullptr || line->quiet())) {
            e.lastL = e.lastR = 0.0f;
            e.moved = false;
            continue;
        }
        const float* l = e.silent ? kSilence.data() : e.l.data();
        const float* r = e.silent ? kSilence.data() : e.r.data();
        if (line != nullptr) {
            line->process(l, r, x.a.data(), x.b.data(), frames);
            l = x.a.data();
            r = x.b.data();
        }
        if (s.asleep && !any) clear();
        if (std::exchange(e.moved, false)) s.arrivals.add(-l[0], -r[0]);
        e.lastL = l[frames - 1];
        e.lastR = r[frames - 1];
        addAudio(l, s.l.data(), frames);
        addAudio(r, s.r.data(), frames);
        if (toStems) io_->stems->add(static_cast<int>(i), l, r, frames);
        any = true;
    }
    if (s.arrivals.busy()) {
        if (s.asleep && !any) clear();
        s.arrivals.process(s.l.data(), s.r.data(), frames);
        any = true;
    }
    return any;
}

bool Graph::hasWork(const TrackPlan& t, const TrackState& s) const noexcept {
    if (!s.notes.idle() || !s.clips.idle() || s.splice.busy() || s.cut == TrackState::Cut::sound) return true;
    if (s.input.target() > 0.0f || s.input.moving()) return true;
    for (int i = 0; i < block_->segmentCount; ++i) {
        const Segment& segment = block_->segments[static_cast<std::size_t>(i)];
        if (monitors(t, segment.playing)) return true;
        if (!segment.playing) continue;
        if (anyClipAt(t.clips.get(), segment.song, segment.frames)) return true;
        if (!t.notes) continue;
        const auto next = std::lower_bound(t.notes->notes.begin(), t.notes->notes.end(), segment.song, [](const PlayNote& n, std::int64_t f) { return n.start < f; });
        if (next != t.notes->notes.end() && next->start < segment.song + segment.frames) return true;
        if (plan_->chaseNotes && segment.jump && next != t.notes->notes.begin() && t.notes->reach[static_cast<std::size_t>(next - t.notes->notes.begin() - 1)] > segment.song) return true;
    }
    for (int i = 0; i < io_->liveCount; ++i) {
        const LiveEvent& e = io_->live[i];
        const int frame = e.event.frame - io_->liveOffset;
        if (frame >= 0 && frame < block_->frames && (e.track == t.live.track || t.live.accepts(e, io_->focus))) return true;
    }
    return false;
}

// Automatic monitoring is for playing and recording. During playback the track is heard on its own.
bool Graph::monitors(const TrackPlan& t, bool playing) const noexcept {
    return t.monitorChannel >= 0 && t.monitorChannel < io_->inputCount && (t.monitorAlways || !playing || io_->recording);
}

void Graph::addInput(const TrackPlan& t, TrackState& s, const Segment& segment, Scratch& x, float* l, float* r) const noexcept {
    s.input.glide(monitors(t, segment.playing) ? 1.0f : 0.0f, kInputFade);
    if (s.input.target() == 0.0f && !s.input.moving()) return;
    const auto channel = [&](int c) {
        const float* in = c >= 0 && c < io_->inputCount ? io_->inputs[c] : nullptr;
        return in != nullptr ? in + segment.offset : kSilence.data();
    };
    const bool stereo = t.monitorStereo && t.monitorChannel + 1 < io_->inputCount;
    GainRamp left = s.input;
    left.apply(channel(t.monitorChannel), x.a.data(), segment.frames);
    s.input.apply(channel(t.monitorChannel + (stereo ? 1 : 0)), x.b.data(), segment.frames);
    addAudio(x.a.data(), l, segment.frames);
    addAudio(x.b.data(), r, segment.frames);
}

// A compressor that sleeps through the beginning of a kick would duck too little what starts in the middle of it.
bool Graph::hearsSidechain(const TrackPlan& t) const noexcept {
    return std::any_of(t.devices.begin(), t.devices.end(), [this](const DevicePlan& d) {
        if (d.sidechain < 0) return false;
        return !plan_->tracks[static_cast<std::size_t>(d.sidechain)].state->silent || (d.sideDelay.line && !d.sideDelay.line->quiet());
    });
}

void Graph::readSidechains(const TrackPlan& t) noexcept {
    for (const DevicePlan& d : t.devices) {
        if (d.sidechain < 0 || !d.sideDelay.line) continue;
        const TrackState& from = *plan_->tracks[static_cast<std::size_t>(d.sidechain)].state;
        d.sideDelay.line->process(from.silent ? kSilence.data() : from.l.data(), from.silent ? kSilence.data() : from.r.data(), d.side->l.data(), d.side->r.data(), block_->frames);
    }
}

void Graph::runSegment(const TrackPlan& t, TrackState& s, const Segment& segment, Scratch& x) noexcept {
    float* l = s.l.data() + segment.offset;
    float* r = s.r.data() + segment.offset;
    x.events->clear();
    int started = s.notes.play(t.notes.get(), segment, plan_->chaseNotes, *x.events);
    started += s.notes.live(t.live, io_->live, io_->liveCount, io_->focus, io_->liveOffset + segment.offset, segment.frames, *x.events);
    if (started > 0) s.notesStarted.fetch_add(static_cast<std::uint32_t>(started), std::memory_order_relaxed);

    s.clips.play(t.clips.get(), *block_, segment, l, r);
    addInput(t, s, segment, x, l, r);

    std::size_t i = 0;
    for (; i < t.devices.size() && t.devices[i].slot->kind() == DeviceKind::noteEffect; ++i) runDevice(s, t.devices[i], segment, x, l, r);
    if (s.cut != TrackState::Cut::nothing) {
        Event stop;
        stop.type = s.cut == TrackState::Cut::sound ? Event::Type::allSoundOff : Event::Type::allNotesOff;
        x.next->clear();
        x.next->add(stop);
        for (const Event& e : *x.events) x.next->add(e);
        std::swap(x.events, x.next);
        s.cut = TrackState::Cut::nothing;
    }
    for (; i < t.devices.size(); ++i) runDevice(s, t.devices[i], segment, x, l, r);
    s.splice.process(l, r, segment.frames);
    runStrip(t, s, segment, l, r);
    s.refresh = false;
}

double Graph::tickAt(const Segment& segment, const Slice& slice, int latency) const noexcept {
    return latency == 0 || !segment.playing ? slice.tick : block_->time->tickAt(segment.arriving(slice.song, latency));
}

PluginTimeline Graph::timelineAt(double tick) const noexcept {
    const TempoMap& map = block_->time->map;
    const auto at = static_cast<Tick>(std::floor(tick));
    const Meter meter = map.meterAt(at);
    PluginTimeline t;
    t.meterNum = meter.num;
    t.meterDen = meter.den;
    t.barStart = ticksToBeats(map.barStart(map.barIndexAt(at)));
    t.looping = plan_->loop.enabled;
    t.loopStart = plan_->loopStart;
    t.loopEnd = plan_->loopEnd;
    t.recording = io_->recording;
    return t;
}

void Graph::automate(const DevicePlan& d, double tick) noexcept {
    for (const AutomatedParam& a : d.automation) d.slot->set(a.index, static_cast<float>(a.curve->at(tick)));
}

void Graph::runDevice(const TrackState& s, const DevicePlan& d, const Segment& segment, Scratch& x, float* l, float* r) noexcept {
    DeviceSlot& slot = *d.slot;
    if (d.main.line) d.main.line->process(l, r, l, r, segment.frames);
    if (isOff(slot)) return;
    DeviceProcessor& processor = slot.processor();
    const bool instrument = slot.kind() == DeviceKind::instrument, noteEffect = slot.kind() == DeviceKind::noteEffect;
    const bool fading = slot.presence.moving() && !noteEffect;

    // Instruments play into their own buffer, which is then added to what is there already: audio clips,
    // the input, other instruments. For the rest the buffer keeps the untouched signal during a fade.
    float* outL = instrument ? x.a.data() : l;
    float* outR = instrument ? x.b.data() : r;
    if (instrument) {
        clearAudio(outL, segment.frames);
        clearAudio(outR, segment.frames);
    } else if (fading) {
        copyAudio(l, x.a.data(), segment.frames);
        copyAudio(r, x.b.data(), segment.frames);
    }

    const float* sideL = nullptr;
    const float* sideR = nullptr;
    if (d.sidechain >= 0) {
        const TrackState& from = *plan_->tracks[static_cast<std::size_t>(d.sidechain)].state;
        const bool delayed = d.sideDelay.line != nullptr;
        sideL = (delayed ? d.side->l.data() : from.silent ? kSilence.data() : from.l.data()) + segment.offset;
        sideR = (delayed ? d.side->r.data() : from.silent ? kSilence.data() : from.r.data()) + segment.offset;
    }

    // Plug-ins get the segment in one piece unless something in them is automated.
    const bool whole = slot.plugin() != nullptr && d.automation.empty();
    const int steps = whole ? 1 : segment.sliceCount;
    x.next->clear();
    int taken = 0;
    for (int i = 0; i < steps; ++i) {
        const Slice& slice = block_->slices[static_cast<std::size_t>(segment.firstSlice + i)];
        const int at = slice.offset - segment.offset, n = whole ? segment.frames : slice.frames;
        const double tick = tickAt(segment, slice, d.arrival);
        if (slice.grid || s.refresh) automate(d, tick);

        x.part->clear();
        for (; taken < x.events->size() && (i + 1 == steps || (*x.events)[taken].frame < at + n); ++taken) {
            Event e = (*x.events)[taken];
            e.frame = std::clamp(e.frame - at, 0, n - 1);
            x.part->add(e);
        }

        ProcessInfo info;
        info.frames = n;
        info.sampleRate = block_->sampleRate;
        info.bpm = d.arrival == 0 ? slice.bpm : block_->time->map.bpmAt(tick);
        info.beat = tick / static_cast<double>(kTicksPerBeat);
        info.playing = segment.playing;
        info.offline = block_->offline;
        info.sidechainL = sideL != nullptr ? sideL + at : nullptr;
        info.sidechainR = sideR != nullptr ? sideR + at : nullptr;
        if (PluginProcessor* plugin = slot.plugin()) plugin->setTimeline(timelineAt(tick));
        const auto shown = processor.visuals.output.written();
        processor.process(info, *x.part, outL + at, outR + at);

        if (noteEffect) {
            for (Event e : *x.part) {
                e.frame = std::clamp(e.frame, 0, n - 1) + at;
                x.next->add(e);
            }
            continue;
        }
        float peakL = peakOf(outL + at, n), peakR = peakOf(outR + at, n);
        if (std::max(peakL, peakR) >= kFault) {     // also NaN and infinity, which would stay in every filter downstream
            clearAudio(outL + at, n);
            clearAudio(outR + at, n);
            processor.reset();
            peakL = peakR = 0.0f;
        }
        if (processor.visuals.output.written() == shown) {      // devices may draw their own picture
            processor.visuals.peakL.store(peakL, std::memory_order_relaxed);
            processor.visuals.peakR.store(peakR, std::memory_order_relaxed);
            processor.visuals.output.writeMono(outL + at, outR + at, n);
        }
    }
    if (noteEffect) std::swap(x.events, x.next);

    if (fading) {
        for (int i = 0; i < segment.frames; ++i) {
            const float g = slot.presence.next(), dry = instrument ? 0.0f : 1.0f - g;
            const auto k = static_cast<std::size_t>(i);
            outL[i] = outL[i] * g + (instrument ? 0.0f : x.a[k] * dry);
            outR[i] = outR[i] * g + (instrument ? 0.0f : x.b[k] * dry);
        }
    } else {
        slot.presence.advance(segment.frames);
    }
    if (isOff(slot)) processor.reset();
    if (instrument) {
        addAudio(outL, l, segment.frames);
        addAudio(outR, r, segment.frames);
    }
}

// ----------------------------------------------------------------------------------- mixer strip
// Sets the gains of all outputs for a song position.
void Graph::aim(const TrackPlan& t, TrackState& s, double tick, int frames) noexcept {
    const double volume = t.volumeCurve ? dbToGain(t.volumeCurve->at(tick)) : t.volume;
    const double pan = t.panCurve ? t.panCurve->at(tick) : t.pan;
    const bool muted = t.muteCurve ? t.muteCurve->at(tick) >= 0.5 : t.muted;

    // Constant power: the sum of the squares does not depend on the pan. The curve is 3 dB lower in the
    // centre than at the sides and is normalised to the centre, so a track that is not panned passes
    // unchanged and one that is panned hard gets 3 dB more on its side.
    double left = 1.0, right = 1.0;
    if (pan != 0.0) {
        const double angle = (std::clamp(pan, -1.0, 1.0) + 1.0) * 0.25 * std::numbers::pi;
        left = pan >= 1.0 ? 0.0 : std::numbers::sqrt2 * std::cos(angle);
        right = pan <= -1.0 ? 0.0 : std::numbers::sqrt2 * std::sin(angle);
    }
    for (const OutputPlan& o : t.outputs) {
        double level = o.levelCurve ? dbToGain(o.levelCurve->at(tick)) : o.level;
        if (muted || !o.audible) level = 0.0;
        const auto gainL = static_cast<float>(o.postFader ? level * volume * left : level), gainR = static_cast<float>(o.postFader ? level * volume * right : level);
        if (s.snap) {
            o.edge->left.snap(gainL);
            o.edge->right.snap(gainR);
        } else {
            o.edge->left.glide(gainL, frames);
            o.edge->right.glide(gainR, frames);
        }
    }
}

void Graph::runStrip(const TrackPlan& t, TrackState& s, const Segment& segment, const float* l, const float* r) noexcept {
    const auto send = [&](int offset, int frames) {
        for (const OutputPlan& o : t.outputs) {
            o.edge->left.apply(l + offset, o.edge->l.data() + segment.offset + offset, frames);
            o.edge->right.apply(r + offset, o.edge->r.data() + segment.offset + offset, frames);
        }
    };
    const Slice* slices = block_->slices.data() + segment.firstSlice;
    if (!t.automated()) {
        if (s.refresh) aim(t, s, slices[0].tick, static_cast<int>(kKnobGlide * block_->sampleRate));
        s.snap = false;
        send(0, segment.frames);
        return;
    }
    // Automated gains run in straight lines from grid line to grid line.
    for (int i = 0; i < segment.sliceCount; ++i) {
        const Slice& slice = slices[i];
        if (s.snap) {
            aim(t, s, tickAt(segment, slice, t.latency), 1);
            s.snap = false;
        }
        if (slice.grid || (i == 0 && s.refresh)) {
            const std::int64_t line = segment.playing ? slice.song + slice.toGrid : slice.song;
            aim(t, s, segment.playing ? block_->time->tickAt(segment.arriving(line, t.latency)) : slice.tick, slice.toGrid);
        }
        send(slice.offset - segment.offset, slice.frames);
    }
}

void Graph::finishOutputs(const TrackPlan& t, TrackState& s) noexcept {
    const int frames = block_->frames;
    for (const OutputPlan& o : t.outputs) {
        EdgeState& e = *o.edge;
        e.silent = s.silent || (peakOf(e.l.data(), frames) == 0.0f && peakOf(e.r.data(), frames) == 0.0f);
        e.quiet = e.silent ? std::min(e.quiet + frames, EdgeState::kLongAgo) : 0;
    }
    const EdgeState& main = *t.outputs.front().edge;
    s.meter.feed(main.silent ? nullptr : main.l.data(), main.silent ? nullptr : main.r.data(), frames, ballistics_);
}

}  // namespace bitlody::engine
