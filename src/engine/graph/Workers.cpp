#include "engine/graph/Workers.h"

#include "engine/graph/Lockfree.h"

#include <algorithm>
#include <thread>

namespace bitlody::engine {

namespace {

// Joins the "Pro Audio" class of the Windows multimedia scheduler, as JUCE's own audio threads do.
// juce::Thread::startRealtimeThread() is no alternative there: it raises the priority of the whole
// process, and the interface and disk threads would then compete with the audio.
class ProAudioPriority {
public:
#if JUCE_WINDOWS
    ProAudioPriority() {
        using Join = void*(__stdcall*)(const wchar_t*, unsigned long*);
        unsigned long task = 0;
        if (const auto join = reinterpret_cast<Join>(library_.getFunction("AvSetMmThreadCharacteristicsW"))) handle_ = join(L"Pro Audio", &task);
    }
    ~ProAudioPriority() {
        using Leave = int(__stdcall*)(void*);
        if (const auto leave = reinterpret_cast<Leave>(library_.getFunction("AvRevertMmThreadCharacteristics")); leave != nullptr && handle_ != nullptr) leave(handle_);
    }

private:
    juce::DynamicLibrary library_{"avrt.dll"};
    void* handle_ = nullptr;
#endif
};

}  // namespace

class Workers::Helper final : public juce::Thread {
public:
    Helper(Workers& owner, int index, const Settings& settings) : Thread("Bitlody audio " + juce::String(index)), owner_(owner), index_(index), settings_(settings), seen_(owner.wake_.load()) {}

    bool begin() {
#if !JUCE_WINDOWS
        if (settings_.realtime) return startRealtimeThread(RealtimeOptions{}.withPeriodMs(1000.0 * settings_.blockFrames / settings_.sampleRate).withApproximateAudioProcessingTime(settings_.blockFrames, settings_.sampleRate));
#endif
        return startThread(settings_.realtime ? Priority::highest : Priority::normal);
    }

private:
    void run() override {
        const juce::ScopedNoDenormals noDenormals;
        std::unique_ptr<ProAudioPriority> priority;
        if (settings_.realtime) priority = std::make_unique<ProAudioPriority>();
        juce::WorkgroupToken token;     // has to be destroyed on this thread
        settings_.workgroup.join(token);

        // Work arrives every few milliseconds, or several times in a row for one audio callback. Staying
        // awake for a moment saves the wake-up time in the second case.
        const auto patience = juce::Time::secondsToHighResolutionTicks(50.0e-6);
        while (!threadShouldExit()) {
            const auto idleSince = juce::Time::getHighResolutionTicks();
            auto now = owner_.wake_.load(std::memory_order_acquire);
            for (int spins = 1; now == seen_; ++spins) {
                if ((spins & 63) != 0 || juce::Time::getHighResolutionTicks() - idleSince < patience) cpuRelax();
                else owner_.wake_.wait(seen_, std::memory_order_acquire);
                now = owner_.wake_.load(std::memory_order_acquire);
            }
            seen_ = now;
            if (!threadShouldExit()) owner_.work(static_cast<std::uint32_t>(now), index_);
        }
    }

    Workers& owner_;
    const int index_;
    const Settings settings_;
    std::int64_t seen_;
};

Workers::Workers() = default;
Workers::~Workers() { stop(); }

int Workers::start(const Settings& settings) {
    stop();
    realtime_ = settings.realtime;
    for (int i = 1; i <= std::min(settings.threads, kMaxThreads); ++i) {
        auto helper = std::make_unique<Helper>(*this, i, settings);
        if (!helper->begin()) break;
        threads_.push_back(std::move(helper));
    }
    return threads();
}

void Workers::stop() {
    for (auto& t : threads_) t->signalThreadShouldExit();
    wake_.fetch_add(1, std::memory_order_acq_rel);
    wake_.notify_all();
    for (auto& t : threads_) t->stopThread(5000);
    threads_.clear();
    round_ = static_cast<std::uint32_t>(wake_.load());
}

void Workers::run(const std::vector<WorkNode>& nodes, const std::vector<int>& ready, Job job, void* context) noexcept {
    const int count = static_cast<int>(nodes.size());
    jassert(count <= kMaxNodes);
    nodes_ = nodes.data();
    job_ = job;
    context_ = context;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        waiting_[i].store(nodes[i].waitsFor, std::memory_order_relaxed);
        line_[i].store(i < ready.size() ? ready[i] : -1, std::memory_order_relaxed);
    }
    filled_.store(static_cast<int>(ready.size()), std::memory_order_relaxed);
    done_.store(0, std::memory_order_relaxed);
    ++round_;
    claim_.store(pack(round_, count), std::memory_order_release);
    if (!threads_.empty()) {
        wake_.store(static_cast<std::int64_t>(round_), std::memory_order_release);
        wake_.notify_all();
    }
    work(round_, 0);
    for (int spins = 0; done_.load(std::memory_order_acquire) < count;) linger(spins);
}

// Audio threads are only interrupted by each other, so the wait is short. An ordinary thread may be waiting for
// one that has lost its core to another program, and gets on faster when it steps aside.
void Workers::linger(int& spins) const noexcept {
    if (realtime_ || ++spins < 500) cpuRelax();
    else std::this_thread::yield();
}

void Workers::work(std::uint32_t round, int thread) noexcept {
    for (;;) {
        auto claim = claim_.load(std::memory_order_acquire);
        do {
            if (static_cast<std::uint32_t>(claim >> 32) != round || (claim & 0xffff) >= ((claim >> 16) & 0xffff)) return;
        } while (!claim_.compare_exchange_weak(claim, claim + 1, std::memory_order_acq_rel, std::memory_order_acquire));

        // Whoever holds an earlier place is busy with a node that will fill this one, so this ends.
        const auto place = static_cast<std::size_t>(claim & 0xffff);
        int node = line_[place].load(std::memory_order_acquire);
        for (int spins = 0; node < 0; node = line_[place].load(std::memory_order_acquire)) linger(spins);
        job_(context_, node, thread);
        for (const int next : nodes_[node].unlocks)
            if (waiting_[static_cast<std::size_t>(next)].fetch_sub(1, std::memory_order_acq_rel) == 1)
                line_[static_cast<std::size_t>(filled_.fetch_add(1, std::memory_order_acq_rel))].store(next, std::memory_order_release);
        done_.fetch_add(1, std::memory_order_release);
    }
}

}  // namespace bitlody::engine
