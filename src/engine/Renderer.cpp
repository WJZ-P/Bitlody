#include "engine/Renderer.h"

#include "core/Edit.h"
#include "engine/ClipAudio.h"
#include "engine/Freeze.h"
#include "engine/graph/Graph.h"
#include "engine/graph/PlanBuilder.h"

#include <algorithm>
#include <cmath>
#include <new>
#include <optional>
#include <set>
#include <utility>

namespace bitlody::engine {

namespace {

constexpr int kPluginBlock = 512;               // many plug-ins are not happy with more
constexpr double kLongestTail = 600.0;          // seconds
constexpr double kEndFade = 0.1;                // seconds, when something still sounds at the very end
constexpr float kAudible = 3.0e-5f;             // -90 dB: what is below at the end is cut off

double now() noexcept { return juce::Time::getMillisecondCounterHiRes() * 0.001; }

// A stereo recording of known length that is filled piece by piece. What lies outside of it is ignored.
struct Tape {
    Tape(std::int64_t frames, double sampleRate) : audio(AudioData::silence(2, frames, sampleRate)) {}

    void write(std::int64_t at, const float* l, const float* r, int count) noexcept {
        const std::int64_t from = std::max<std::int64_t>(0, -at), to = std::min<std::int64_t>(count, audio.frames() - at);
        if (to <= from) return;
        const int n = static_cast<int>(to - from);
        copyAudio(l + from, audio.channels[0].data() + at + from, n);
        copyAudio(r + from, audio.channels[1].data() + at + from, n);
        if (std::max(peakOf(l + from, n), peakOf(r + from, n)) < kAudible) return;
        for (std::int64_t i = to; i > from; --i) {
            if (std::max(std::abs(l[i - 1]), std::abs(r[i - 1])) < kAudible) continue;
            sounding = std::max(sounding, at + i);
            break;
        }
    }
    void finish(std::int64_t frames, std::int64_t fade) {
        for (auto& channel : audio.channels) {
            channel.resize(static_cast<std::size_t>(frames));
            for (std::int64_t i = 0; i < std::min(fade, frames); ++i) channel[static_cast<std::size_t>(frames - 1 - i)] *= static_cast<float>(i) / static_cast<float>(fade);
        }
    }

    AudioData audio;
    std::int64_t sounding = 0;                  // the end of what can be heard
};

struct Stems final : Graph::StemSink {
    void add(int input, const float* l, const float* r, int frames) noexcept override { tapes[static_cast<std::size_t>(input)].write(position, l, r, frames); }
    std::vector<Tape> tapes;                    // by input of the master
    std::int64_t position = 0;
};

int threadsForRendering() { return std::clamp(juce::SystemStats::getNumCpus() - 2, 0, Workers::kMaxThreads); }

Error tooBig(bool stems) { return makeError("out_of_memory", "There is not enough memory for this render.", stems ? "Render without stems, or a shorter part." : "Render a shorter part."); }
Error cancelledError() { return makeError("cancelled", "Rendering was cancelled."); }

}  // namespace

class Renderer::Worker final : public juce::Thread {
public:
    explicit Worker(std::function<void()> work) : Thread("Bitlody render"), work_(std::move(work)) { startThread(Priority::normal); }
    ~Worker() override { stopThread(-1); }
    void run() override { work_(); }

private:
    const std::function<void()> work_;
};

struct Renderer::Task {
    RenderRequest request;
    bool chaseNotes = false;
    std::shared_ptr<RenderJob> job = std::make_shared<RenderJob>();
    Done done;
    double began = now();
    Tick start = 0, end = 0;
    bool plugins = false;                                   // some are used
    std::unique_ptr<DeviceRack> rack;                       // null until it is its turn
    std::function<bool(const Track&, const Device&)> wanted;
    std::optional<Result<RenderResult>> result;             // written by the worker before `finished`
    std::atomic<bool> finished{false};
    std::unique_ptr<Worker> worker;                         // the last member: it uses the others
};

Renderer::Renderer(Setup setup) : setup_(std::move(setup)) {}

Renderer::~Renderer() {
    for (const auto& task : tasks_) task->job->cancelled = true;
    tasks_.clear();
    cancelPendingUpdate();
}

void Renderer::later() {
    if (juce::MessageManager::getInstanceWithoutCreating() != nullptr) triggerAsyncUpdate();
}

// ------------------------------------------------------------------------------------ message thread
std::shared_ptr<RenderJob> Renderer::start(RenderRequest request, bool chaseNotes, Done done) {
    auto task = std::make_unique<Task>();
    request.project = playbackProject(std::move(request.project));
    task->request = std::move(request);
    task->chaseNotes = chaseNotes;
    task->done = std::move(done);
    const auto job = task->job;
    tasks_.push_back(std::move(task));
    later();
    return job;
}

void Renderer::poll() {
    if (std::exchange(polling_, true)) return;              // `done` may start the next render or run the message loop
    while (!tasks_.empty()) {
        Task& task = *tasks_.front();
        if (!task.rack && !task.result) prepare(task);
        if (!task.result && !task.worker) {
            if (task.job->cancelled) task.result = cancelledError();
            else if (task.rack->loadingPlugins()) break;    // its news() calls poll() again
            else task.worker = std::make_unique<Worker>([this, &task] {
                task.result = render(task);
                task.finished = true;
                later();
            });
        }
        if (task.worker && !task.finished) break;
        const auto finished = std::move(tasks_.front());
        tasks_.pop_front();
        finished->worker.reset();
        finished->rack.reset();                             // ends the plug-ins, which has to happen on this thread
        finished->job->progress = 1.0f;
        if (finished->done) finished->done(std::move(*finished->result));
    }
    polling_ = false;
}

// Checks the request and creates the plug-ins.
void Renderer::prepare(Task& task) {
    RenderRequest& r = task.request;
    const Project& project = *r.project;
    if (!(r.sampleRate >= 8000.0 && r.sampleRate <= 384000.0)) {
        task.result = makeError("invalid_params", "A sample rate of " + edit::numberText(r.sampleRate, 0) + " Hz is not possible.", "Usual rates are 44100, 48000 and 96000 Hz.");
        return;
    }
    for (const TrackId id : r.only) {
        if (project.findTrack(id) != nullptr) continue;
        task.result = makeError("not_found", "There is no track " + id.str() + " in the song.");
        return;
    }
    task.start = r.useLoopRange ? project.loop.start : std::max<Tick>(0, r.start);
    task.end = r.useLoopRange ? project.loop.end : r.end > 0 ? r.end : project.contentEnd();
    if (task.end <= task.start) {
        task.result = makeError("out_of_range", project.contentEnd() == 0 ? std::string("The song has no clips yet, so there is nothing to render.") : "There is nothing to render: the range ends at beat " + edit::beatsText(task.end) + " and starts at beat " + edit::beatsText(task.start) + ".",
                                "The last clip ends at beat " + edit::beatsText(project.contentEnd()) + ".");
        return;
    }

    // Only devices that somebody hears.
    PlanBuilder probe;
    PlanBuilder::Request request{project, r.sampleRate};
    request.only = r.only.empty() ? nullptr : &r.only;
    request.prune = true;
    std::set<TrackId> needed;
    const auto plan = probe.build(request);
    for (const TrackPlan& t : plan->tracks) needed.insert(t.state->id);
    // The system would hand out more memory than it has and then come to a standstill.
    const double seconds = plan->time->map.ticksToSeconds(static_cast<double>(task.end)) - plan->time->map.ticksToSeconds(static_cast<double>(task.start)) + r.tailSeconds;
    const double bytes = seconds * r.sampleRate * 2.0 * sizeof(float) * static_cast<double>(1 + (r.stems ? plan->tracks.back().inputs.size() : 0));
    if (bytes > 0.5e6 * juce::SystemStats::getMemorySizeInMegabytes()) {
        task.result = tooBig(r.stems);
        return;
    }
    task.wanted = [needed = std::move(needed)](const Track& track, const Device& device) { return device.enabled && needed.count(track.id) > 0; };

    DeviceRack::Setup setup;
    setup.specs = setup_.specs;
    setup.createPlugin = setup_.createPlugin;
    setup.loadMedia = setup_.loadMedia;
    setup.loadFile = setup_.loadFile;
    setup.threads = 4;
    setup.offline = true;
    task.rack = std::make_unique<DeviceRack>(std::move(setup));
    task.rack->news = [this] { later(); };
    task.rack->prepare(r.sampleRate, kPluginBlock);
    task.rack->follow(r.project, [&task](const Track& t, const Device& d) {
        const bool plugin = d.isPlugin() && task.wanted(t, d);
        task.plugins |= plugin;
        return plugin;
    });
}

// ------------------------------------------------------------------------------------ worker thread
Result<RenderResult> Renderer::render(Task& task) const {
    const Project& project = *task.request.project;
    const RenderRequest& request = task.request;
    const std::atomic<bool>& cancelled = task.job->cancelled;
    try {
        const juce::ScopedNoDenormals noDenormals;
        const double rate = request.sampleRate;
        DeviceRack& rack = *task.rack;
        rack.follow(request.project, task.wanted);          // the built-in devices
        rack.wait();
        (void)rack.poll();

        // Recordings are loaded, then stretched, so it takes several attempts until everything is there.
        ClipAudio clips(setup_.loadMedia, std::max(1, threadsForRendering()), juce::Thread::Priority::normal);
        std::atomic<bool> arrived{false};
        clips.arrived = [&arrived] { arrived = true; };
        PlanBuilder builder;
        std::unique_ptr<const Plan> plan;
        do {
            arrived = false;
            PlanBuilder::Request r{project, rate};
            r.chaseNotes = task.chaseNotes;
            r.device = [&rack](DeviceId id) { return rack.playable(id); };
            r.clipSource = [&](const Clip& clip, const SongTime& time) { return clips.source(clip, project, time); };
            r.only = request.only.empty() ? nullptr : &request.only;
            r.prune = true;
            clips.begin();
            plan = builder.build(r);
            clips.end();
            clips.wait(&cancelled);
        } while (arrived && !cancelled);

        RenderResult result;
        for (const TrackPlan& t : plan->tracks) {
            const Track& track = *project.findTrack(t.state->id);
            for (const auto& device : track.devices) {
                const DeviceStatus status = device->enabled ? rack.status(device->id) : DeviceStatus{};
                if (status.state == DeviceState::ready) continue;
                result.warnings.push_back("\"" + device->name + "\" on \"" + track.name + "\"" + (rack.playable(device->id) ? ": " : " was left out: ") + status.message);
                result.warningsZh.push_back("“" + track.name + "”上的“" + device->name + (rack.playable(device->id) ? "”没有完全就绪。" : "”无法加载，已跳过。"));
            }
        }
        for (const MediaId id : clips.unreadable())
            if (const Media* media = project.findMedia(id)) {
                result.warnings.push_back("The audio file \"" + media->name + "\" could not be read.");
                result.warningsZh.push_back("音频文件“" + media->name + "”无法读取。");
            }
        result.warnings.insert(result.warnings.end(), plan->warnings.begin(), plan->warnings.end());
        result.warningsZh.insert(result.warningsZh.end(), plan->warningsZh.begin(), plan->warningsZh.end());

        Transport transport;
        Graph graph;
        graph.adopt(*plan, nullptr, transport);
        transport.locate(static_cast<double>(task.start));
        transport.play();
        const std::int64_t length = plan->time->frameAt(static_cast<double>(task.end)) - plan->time->frameAt(static_cast<double>(task.start));
        const std::int64_t tail = std::isfinite(request.tailSeconds) ? static_cast<std::int64_t>(std::clamp(request.tailSeconds, 0.0, kLongestTail) * rate) : 0;
        const std::int64_t all = length + tail + plan->latency;
        const TrackPlan& master = plan->tracks.back();

        Tape mix(length + tail, rate);
        Stems stems;
        if (request.stems) stems.tapes.assign(master.inputs.size(), Tape(length + tail, rate));
        Block block;
        block.sampleRate = rate;
        block.offline = true;
        Graph::Io io;
        io.stems = request.stems ? &stems : nullptr;
        const int blockFrames = task.plugins ? kPluginBlock : kMaxBlock;
        Workers workers;
        workers.start({threadsForRendering(), false, rate, blockFrames, {}});
        for (std::int64_t done = 0; done < all;) {
            if (cancelled) return cancelledError();
            if (done == length) transport.stop();           // from here on everything only fades away
            const std::int64_t left = (done < length ? length : all) - done;
            const int n = transport.advance(static_cast<int>(std::min<std::int64_t>(left, blockFrames)), block);
            stems.position = done - plan->masterArrival;
            graph.run(*plan, block, io, workers, Graph::Threads::all);
            mix.write(done - plan->latency, graph.left(), graph.right(), n);
            done += n;
            task.job->progress = static_cast<float>(static_cast<double>(done) / static_cast<double>(all));
        }

        std::int64_t end = std::max(length, mix.sounding);
        for (const Tape& t : stems.tapes) end = std::max(end, t.sounding);
        const std::int64_t fade = tail > 0 && end == length + tail ? std::min(tail, static_cast<std::int64_t>(kEndFade * rate)) : 0;
        mix.finish(end, fade);
        result.mix = std::move(mix.audio);
        for (std::size_t i = 0; i < stems.tapes.size(); ++i) {
            if (stems.tapes[i].sounding == 0) continue;     // nothing was ever heard
            stems.tapes[i].finish(end, fade);
            const Track& track = *project.findTrack(plan->tracks[static_cast<std::size_t>(master.inputs[i].from)].state->id);
            result.stems.emplace_back(track.name, std::move(stems.tapes[i].audio));
        }
        result.elapsedSeconds = now() - task.began;
        return result;
    } catch (const std::bad_alloc&) {
        return tooBig(request.stems);
    }
}

}  // namespace bitlody::engine
