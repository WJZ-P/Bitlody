#pragma once
// Minimal observer: signal.connect(fn) returns a Connection that disconnects when destroyed.
// Single-threaded (message thread). Slots may connect or disconnect while the signal is firing.
#include <algorithm>
#include <functional>
#include <memory>
#include <vector>

namespace bitlody {

class Connection {
public:
    Connection() = default;
    explicit Connection(std::shared_ptr<bool> alive) : alive_(std::move(alive)) {}
    Connection(Connection&&) noexcept = default;
    Connection& operator=(Connection&& o) noexcept { disconnect(); alive_ = std::move(o.alive_); return *this; }
    ~Connection() { disconnect(); }
    void disconnect() noexcept { if (alive_) { *alive_ = false; alive_.reset(); } }

private:
    std::shared_ptr<bool> alive_;
};

template <class... Args>
class Signal {
public:
    [[nodiscard]] Connection connect(std::function<void(Args...)> fn) {
        auto alive = std::make_shared<bool>(true);
        slots_.push_back(std::make_shared<Slot>(Slot{alive, std::move(fn)}));
        return Connection(std::move(alive));
    }

    void operator()(Args... args) const {
        const auto current = slots_;   // copy: slots may change while firing
        for (const auto& s : current)
            if (*s->alive) s->fn(args...);
        slots_.erase(std::remove_if(slots_.begin(), slots_.end(), [](const auto& s) { return !*s->alive; }), slots_.end());
    }

private:
    struct Slot { std::shared_ptr<bool> alive; std::function<void(Args...)> fn; };
    mutable std::vector<std::shared_ptr<Slot>> slots_;
};

}  // namespace bitlody
