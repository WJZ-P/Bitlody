#pragma once
// Runs the audio graph for a song without the engine around it: no threads of its own, no message loop.
#include "engine/ClipAudio.h"
#include "engine/graph/Graph.h"
#include "engine/graph/PlanBuilder.h"
#include "engine/graph/Workers.h"
#include "TestDevices.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::testing {

struct Stereo {
    std::vector<float> l, r;
    std::size_t size() const { return l.size(); }
};

class GraphRig {
public:
    explicit GraphRig(Project p, double sampleRate = 48000.0, std::function<AudioDataPtr(const Media&)> media = {}) : rate_(sampleRate) {
        if (media) {
            clips_ = std::make_unique<engine::ClipAudio>(std::move(media), 2);
            clips_->arrived = [this] { arrived_ = true; };
        }
        set(std::move(p));
    }

    // Follows a new state of the song, as the engine does.
    void set(Project p) {
        project_ = std::make_unique<Project>(std::move(p));
        for (const auto& t : project_->tracks) addDevices(*t);
        addDevices(*project_->master);
        rebuild();
    }

    void rebuild() {
        engine::PlanBuilder::Request request{*project_, rate_, loop, chase, {}, {}, {}, nullptr, prune};
        request.device = [this](DeviceId id) { const auto it = slots_.find(id); return it == slots_.end() ? nullptr : it->second; };
        request.midiInput = [](const std::string&) { return engine::LiveRouting::kAnyDevice; };
        if (clips_) request.clipSource = [this](const Clip& c, const engine::SongTime& t) { return clips_->source(c, *project_, t); };
        std::unique_ptr<const engine::Plan> next;
        do {                    // recordings are loaded first, then stretched
            arrived_ = false;
            if (clips_) clips_->begin();
            next = builder.build(request);
            if (clips_) clips_->end();
            if (clips_) clips_->wait();
        } while (arrived_);
        graph.adopt(*next, plan.get(), transport);
        plan = std::move(next);
    }

    // Continues for `frames` frames and returns what is heard.
    Stereo run(int frames) {
        Stereo out;
        auto block = std::make_unique<engine::Block>();
        while (static_cast<int>(out.size()) < frames) {
            block->sampleRate = rate_;
            block->offline = false;
            const int n = transport.advance(std::min(blockSize, frames - static_cast<int>(out.size())), *block);
            graph.run(*plan, *block, io, workers, threads);
            out.l.insert(out.l.end(), graph.left(), graph.left() + n);
            out.r.insert(out.r.end(), graph.right(), graph.right() + n);
            io.liveCount = 0;
        }
        return out;
    }
    Stereo play(double beat, int frames) {
        transport.locate(static_cast<double>(beatsToTicks(beat)));
        transport.play();
        return run(frames);
    }

    const Project& project() const { return *project_; }
    engine::DeviceSlot& slot(DeviceId id) { return *slots_.at(id); }

    bool loop = true, chase = false, prune = false;
    int blockSize = 256;
    engine::Graph::Threads threads = engine::Graph::Threads::single;
    engine::Graph::Io io;
    engine::Workers workers;
    engine::PlanBuilder builder;
    engine::Transport transport;
    engine::Graph graph;
    std::unique_ptr<const engine::Plan> plan;

private:
    void addDevices(const Track& t) {
        for (const auto& d : t.devices) {
            const DeviceSpec& s = testDevice(d->type);
            auto& slot = slots_[d->id];
            if (!slot) {
                slot = std::make_shared<engine::DeviceSlot>(s, s.create());
                slot->processor().prepare(rate_, engine::kGrid);
                slot->processor().setState(*d->state, {});
            }
            for (std::size_t i = 0; i < s.params.size(); ++i) {
                const auto it = d->params.find(s.params[i].id);
                slot->turnKnob(static_cast<int>(i), static_cast<float>(it != d->params.end() ? it->second : s.params[i].def));
            }
            slot->followKnobs([](int) { return false; });
        }
    }

    const double rate_;
    std::atomic<bool> arrived_{false};
    std::unique_ptr<engine::ClipAudio> clips_;
    std::unique_ptr<Project> project_;
    std::map<DeviceId, std::shared_ptr<engine::DeviceSlot>> slots_;
};

// Frames where the signal is not zero.
inline std::vector<int> hits(const std::vector<float>& x, float above = 1.0e-4f) {
    std::vector<int> out;
    for (std::size_t i = 0; i < x.size(); ++i)
        if (std::abs(x[i]) > above) out.push_back(static_cast<int>(i));
    return out;
}

}  // namespace bitlody::testing
