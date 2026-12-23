#pragma once
// Cow<T>: a copy-on-write value. Copying a Cow shares the object; edit() makes it unique first.
//
// The whole song is a tree of Cow nodes, so copying a Project is cheap and every past state can be
// kept for undo, handed to the audio engine, or read by another thread while the song is edited.
// Rule: only the thread that owns a Cow may call edit() on it; const access is safe from any
// thread that holds its own copy.
#include <atomic>
#include <memory>
#include <utility>

namespace bitlody {

template <class T>
class Cow {
public:
    Cow() : p_(std::make_shared<T>()) {}
    Cow(T value) : p_(std::make_shared<T>(std::move(value))) {}

    const T& operator*() const noexcept { return *p_; }
    const T* operator->() const noexcept { return p_.get(); }
    const T& get() const noexcept { return *p_; }

    T& edit() {
        if (p_.use_count() != 1)
            p_ = std::make_shared<T>(*p_);
        else
            std::atomic_thread_fence(std::memory_order_acquire);   // pairs with the last release on another thread
        return *p_;
    }

    // Identity: true when both refer to the very same state. Used to find what changed between two projects.
    bool same(const Cow& other) const noexcept { return p_ == other.p_; }
    const void* id() const noexcept { return p_.get(); }
    std::shared_ptr<const T> share() const noexcept { return p_; }

private:
    std::shared_ptr<T> p_;
};

}  // namespace bitlody
