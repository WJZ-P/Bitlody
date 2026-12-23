#pragma once
// Lock-free helpers of the engine, in addition to the ones in dsp/Realtime.h.
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <type_traits>

#if defined(_M_X64) || defined(_M_IX86) || defined(__x86_64__) || defined(__i386__)
#include <immintrin.h>
#elif defined(_M_ARM64)
#include <intrin.h>
#elif defined(__aarch64__) || defined(__arm__)
#include <arm_acle.h>
#endif

namespace bitlody::engine {

// Tells the CPU that this is a short busy-wait.
inline void cpuRelax() noexcept {
#if defined(_M_X64) || defined(_M_IX86) || defined(__x86_64__) || defined(__i386__)
    _mm_pause();
#elif defined(_M_ARM64) || defined(__aarch64__) || defined(__arm__)
    __yield();
#endif
}

// The latest value of a small plain struct: written by one thread, read by any number of others.
// Writing never waits; a reader repeats its copy when it raced with a write.
template <class T>
class Latest {
    static_assert(std::is_trivially_copyable_v<T> && std::is_default_constructible_v<T>);

public:
    Latest() noexcept { write(T{}); }

    void write(const T& value) noexcept {
        std::array<std::uint64_t, kWords> raw{};
        std::memcpy(raw.data(), &value, sizeof(T));
        const auto version = version_.load(std::memory_order_relaxed);
        version_.store(version + 1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        for (std::size_t i = 0; i < kWords; ++i) words_[i].store(raw[i], std::memory_order_relaxed);
        version_.store(version + 2, std::memory_order_release);
    }

    T read() const noexcept {
        std::array<std::uint64_t, kWords> raw{};
        for (;;) {
            const auto before = version_.load(std::memory_order_acquire);
            for (std::size_t i = 0; i < kWords; ++i) raw[i] = words_[i].load(std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_acquire);
            if ((before & 1u) == 0 && version_.load(std::memory_order_relaxed) == before) break;
            cpuRelax();
        }
        T value;
        std::memcpy(static_cast<void*>(&value), raw.data(), sizeof(T));
        return value;
    }

private:
    static constexpr std::size_t kWords = (sizeof(T) + 7) / 8;
    std::array<std::atomic<std::uint64_t>, kWords> words_{};
    std::atomic<std::uint32_t> version_{0};
};

// The newest of a series of plain structs, from one thread to one other. Neither side ever waits, and
// only the last message counts when several arrive between two looks. For messages to the audio thread:
// a reader of Latest may have to repeat its copy, this one does not.
template <class T>
class Mailbox {
    static_assert(std::is_trivially_copyable_v<T>);

public:
    void post(const T& message) noexcept {
        slots_[mine_] = message;
        mine_ = between_.exchange(mine_ | kNew, std::memory_order_acq_rel) & kIndex;
    }
    // Returns false when nothing has arrived since the last time.
    bool take(T& out) noexcept {
        if ((between_.load(std::memory_order_relaxed) & kNew) == 0) return false;
        theirs_ = between_.exchange(theirs_, std::memory_order_acq_rel) & kIndex;
        out = slots_[theirs_];
        return true;
    }

private:
    static constexpr unsigned kIndex = 3, kNew = 4;
    std::array<T, 3> slots_{};
    unsigned mine_ = 0, theirs_ = 1;
    std::atomic<unsigned> between_{2};
};

// Bounded queue for several producers and one consumer (D. Vyukov's design). MIDI devices each have
// their own thread, and the message thread injects notes as well.
template <class T, std::size_t Capacity>
class MpscQueue {
    static_assert((Capacity & (Capacity - 1)) == 0, "capacity must be a power of two");

public:
    MpscQueue() noexcept {
        for (std::size_t i = 0; i < Capacity; ++i) cells_[i].turn.store(i, std::memory_order_relaxed);
    }
    bool push(const T& value) noexcept {
        auto at = write_.load(std::memory_order_relaxed);
        for (;;) {
            Cell& cell = cells_[at & (Capacity - 1)];
            const auto turn = cell.turn.load(std::memory_order_acquire);
            const auto lead = static_cast<std::ptrdiff_t>(turn) - static_cast<std::ptrdiff_t>(at);
            if (lead < 0) return false;     // full
            if (lead == 0 && write_.compare_exchange_weak(at, at + 1, std::memory_order_relaxed)) {
                cell.value = value;
                cell.turn.store(at + 1, std::memory_order_release);
                return true;
            }
            if (lead > 0) at = write_.load(std::memory_order_relaxed);
        }
    }
    bool pop(T& out) noexcept {
        Cell& cell = cells_[read_ & (Capacity - 1)];
        if (cell.turn.load(std::memory_order_acquire) != read_ + 1) return false;
        out = cell.value;
        cell.turn.store(read_ + Capacity, std::memory_order_release);
        ++read_;
        return true;
    }

private:
    struct Cell { std::atomic<std::size_t> turn{0}; T value{}; };
    std::array<Cell, Capacity> cells_;
    alignas(64) std::atomic<std::size_t> write_{0};
    alignas(64) std::size_t read_ = 0;      // consumer only
};

// Like Handover in dsp/Realtime.h, but in two steps, so that the audio thread can look at the old and
// the new object together while it moves over: take() the new one, then retire() the old one.
template <class T>
class Exchange {
public:
    ~Exchange() { delete incoming_.load(); collect(); }

    // ---- One normal thread. Objects are only destroyed in here.
    void publish(std::unique_ptr<const T> next) {
        delete incoming_.exchange(next.release(), std::memory_order_acq_rel);
        collect();
    }
    void collect() {
        delete retired_[0].exchange(nullptr, std::memory_order_acq_rel);
        delete retired_[1].exchange(nullptr, std::memory_order_acq_rel);
    }

    // ---- Audio thread. Null when there is nothing new, or while the last retired objects wait for collect().
    const T* take() noexcept {
        if (incoming_.load(std::memory_order_relaxed) == nullptr) return nullptr;
        if (retired_[0].load(std::memory_order_relaxed) != nullptr && retired_[1].load(std::memory_order_relaxed) != nullptr) return nullptr;
        return incoming_.exchange(nullptr, std::memory_order_acq_rel);
    }
    void retire(const T* old) noexcept {
        if (old == nullptr) return;
        auto& slot = retired_[0].load(std::memory_order_relaxed) == nullptr ? retired_[0] : retired_[1];
        slot.store(old, std::memory_order_release);
    }

private:
    std::atomic<const T*> incoming_{nullptr};
    std::array<std::atomic<const T*>, 2> retired_{};
};

}  // namespace bitlody::engine
