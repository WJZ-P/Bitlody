#pragma once
// Threads that help the audio thread with big songs. run() works through a set of nodes that depend on
// each other; the calling thread takes part, so it also works with no helpers at all. Nothing in run()
// allocates or locks.
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace bitlody::engine {

struct WorkNode {
    int waitsFor = 0;               // number of nodes that must be finished before this one
    std::vector<int> unlocks;       // nodes that wait for this one
};

class Workers {
public:
    static constexpr int kMaxNodes = 2048, kMaxThreads = 16;

    struct Settings {
        int threads = 0;                        // in addition to the caller of run()
        bool realtime = false;                  // audio priority; false: ordinary background threads
        double sampleRate = 48000.0;
        int blockFrames = 256;
        juce::AudioWorkgroup workgroup;         // of the audio device (macOS), may be empty
    };

    Workers();
    ~Workers();

    // Not while run() is active. start() returns how many threads are available.
    int start(const Settings& settings);
    void stop();
    int threads() const noexcept { return static_cast<int>(threads_.size()); }

    // Calls job(context, node, thread) once for every node, dependencies first. `thread` is 0 for the
    // caller and 1..threads() for the helpers. `ready` lists the nodes that wait for nothing, in the order
    // in which they should be started.
    using Job = void (*)(void* context, int node, int thread) noexcept;
    void run(const std::vector<WorkNode>& nodes, const std::vector<int>& ready, Job job, void* context) noexcept;

private:
    class Helper;
    void work(std::uint32_t round, int thread) noexcept;
    void linger(int& spins) const noexcept;     // while another thread finishes something

    // claim_ packs the number of the round, the number of nodes and the next place in line, so that a
    // helper that wakes up late can never take a node of a later round by mistake.
    static constexpr std::uint64_t pack(std::uint32_t round, int count) noexcept { return (static_cast<std::uint64_t>(round) << 32) | (static_cast<std::uint64_t>(count) << 16); }

    std::vector<std::unique_ptr<Helper>> threads_;
    bool realtime_ = false;
    const WorkNode* nodes_ = nullptr;
    Job job_ = nullptr;
    void* context_ = nullptr;
    std::uint32_t round_ = 0;
    alignas(64) std::atomic<std::uint64_t> claim_{0};
    alignas(64) std::atomic<std::int64_t> wake_{0};
    alignas(64) std::atomic<int> filled_{0};
    std::atomic<int> done_{0};
    std::array<std::atomic<int>, kMaxNodes> line_{};        // nodes in the order in which they became ready, -1 = not yet
    std::array<std::atomic<int>, kMaxNodes> waiting_{};
};

}  // namespace bitlody::engine
