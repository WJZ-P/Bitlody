#pragma once
// Building blocks for code that runs on the audio thread. Rules for that code, everywhere in Bitlody:
// no memory allocation or release, no locks, no file or console access, no exceptions, bounded loops.
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace bitlody {

// Single producer, single consumer queue. Capacity must be a power of two; holds Capacity - 1 items.
template <class T, std::size_t Capacity>
class SpscQueue {
    static_assert((Capacity & (Capacity - 1)) == 0, "capacity must be a power of two");

public:
    bool push(T value) noexcept {
        const auto w = write_.load(std::memory_order_relaxed);
        const auto next = (w + 1) & (Capacity - 1);
        if (next == read_.load(std::memory_order_acquire)) return false;
        items_[w] = std::move(value);
        write_.store(next, std::memory_order_release);
        return true;
    }
    bool pop(T& out) noexcept {
        const auto r = read_.load(std::memory_order_relaxed);
        if (r == write_.load(std::memory_order_acquire)) return false;
        out = std::move(items_[r]);
        read_.store((r + 1) & (Capacity - 1), std::memory_order_release);
        return true;
    }
    bool empty() const noexcept { return read_.load(std::memory_order_acquire) == write_.load(std::memory_order_acquire); }

private:
    std::array<T, Capacity> items_{};
    alignas(64) std::atomic<std::size_t> write_{0};
    alignas(64) std::atomic<std::size_t> read_{0};
};

// Hands immutable objects from a normal thread to the audio thread. publish() and collect() are
// called by one normal thread; current() by the audio thread once per block. Old objects are only
// destroyed inside publish()/collect(), never on the audio thread.
template <class T>
class Handover {
public:
    ~Handover() { delete incoming_.load(); delete active_; collect(); }

    void publish(std::unique_ptr<const T> next) {
        delete incoming_.exchange(next.release(), std::memory_order_acq_rel);
        collect();
    }
    void collect() {
        const T* old = nullptr;
        while (retired_.pop(old)) delete old;
    }
    // Audio thread. The pointer stays valid until the next call of current().
    const T* current() noexcept {
        // Leave the new object waiting when the retired queue is full, rather than leaking or freeing here.
        if (incoming_.load(std::memory_order_relaxed) != nullptr) {
            if (active_ == nullptr || retired_.push(active_)) active_ = incoming_.exchange(nullptr, std::memory_order_acq_rel);
        }
        return active_;
    }

private:
    std::atomic<const T*> incoming_{nullptr};
    const T* active_ = nullptr;
    SpscQueue<const T*, 64> retired_;
};

// Most recent audio for oscilloscopes and spectra. The audio thread writes, the UI reads the last N
// samples; a read may tear when it races with a write, which is harmless for a picture.
class ScopeBuffer {
public:
    static constexpr std::size_t kSize = 8192;
    void write(const float* samples, int count) noexcept {
        auto w = position_.load(std::memory_order_relaxed);
        for (int i = 0; i < count; ++i) data_[(w + static_cast<std::size_t>(i)) & (kSize - 1)].store(samples[i], std::memory_order_relaxed);
        position_.store(w + static_cast<std::size_t>(count), std::memory_order_release);
    }
    void writeMono(const float* l, const float* r, int count) noexcept {
        auto w = position_.load(std::memory_order_relaxed);
        for (int i = 0; i < count; ++i) data_[(w + static_cast<std::size_t>(i)) & (kSize - 1)].store(0.5f * (l[i] + r[i]), std::memory_order_relaxed);
        position_.store(w + static_cast<std::size_t>(count), std::memory_order_release);
    }
    // Copies the newest `count` (<= kSize) samples, oldest first.
    void read(float* out, int count) const noexcept {
        const auto w = position_.load(std::memory_order_acquire);
        for (int i = 0; i < count; ++i) out[i] = data_[(w - static_cast<std::size_t>(count) + static_cast<std::size_t>(i)) & (kSize - 1)].load(std::memory_order_relaxed);
    }
    std::uint64_t written() const noexcept { return position_.load(std::memory_order_acquire); }

private:
    std::array<std::atomic<float>, kSize> data_{};
    std::atomic<std::size_t> position_{0};
};

// One-pole smoothing for parameters, to avoid zipper noise.
class Smoothed {
public:
    void prepare(double sampleRate, double milliseconds) noexcept { k_ = static_cast<float>(1.0 - std::exp(-1000.0 / (milliseconds * sampleRate))); }
    void set(float target) noexcept { target_ = target; }
    void snap(float value) noexcept { target_ = value_ = value; }
    void snap() noexcept { value_ = target_; }
    float next() noexcept { value_ += (target_ - value_) * k_; return value_; }
    float skip(int frames) noexcept { value_ = target_ + (value_ - target_) * std::pow(1.0f - k_, static_cast<float>(frames)); return value_; }
    float value() const noexcept { return value_; }
    float target() const noexcept { return target_; }
    bool moving() const noexcept { return std::abs(target_ - value_) > 1.0e-5f * (1.0f + std::abs(target_)); }

private:
    float k_ = 1.0f, value_ = 0.0f, target_ = 0.0f;
};

}  // namespace bitlody
