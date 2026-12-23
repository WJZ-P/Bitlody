#include "host/MidiHub.h"

#include "host/MidiEvents.h"
#include "host/Text.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <set>
#include <utility>

namespace bitlody {

using namespace host;

namespace {

constexpr int kLostMs = 20;         // a device cannot be taken apart inside its own callback, so the timer closes it
constexpr int kRetryMs = 3000;      // Windows gives a device to one program only: until the other one lets go

double now() noexcept { return juce::Time::getMillisecondCounterHiRes() * 0.001; }

// What one device is holding down, so that it can be let go when the device disappears.
struct HeldKeys {
    std::array<std::array<bool, 128>, 16> down{};
    std::array<bool, 16> pedal{};
};

}  // namespace

struct MidiHub::Impl final : private juce::Timer {
    // One MIDI input, whether it is there or not. Never removed, because LiveMidi::device is its position.
    struct Device final : juce::MidiInputCallback, juce::ump::DisconnectionListener {
        Device(Impl& h, int i, std::string deviceId, std::string deviceName) : hub(h), index(i), id(std::move(deviceId)), name(std::move(deviceName)) {}
        ~Device() override { close(); }

        void open() {
            if (input) return;
            input = juce::MidiInput::openDevice(toJuce(id), this);
            if (!input) return;         // another program has it, or it has just gone
            lost = false;
            input->addDisconnectionListener(*this);
            input->start();
        }
        void close() {
            if (!input) return;
            input->stop();
            input->removeDisconnectionListener(*this);
            input.reset();              // no callbacks from here on
        }
        void handleIncomingMidiMessage(juce::MidiInput*, const juce::MidiMessage& m) override {
            // Some drivers have a clock of their own; what they say must be close to now to be true.
            const double stamp = m.getTimeStamp(), arrived = now();
            const double time = std::abs(stamp - arrived) < 1.0 ? std::min(stamp, arrived) : arrived;
            for (const auto& e : decodeMidi(m.getRawData(), m.getRawDataSize())) hub.deliver(e, time, index, held);
        }
        void disconnected() override {
            lost = true;
            hub.startTimer(kLostMs);
        }

        Impl& hub;
        const int index;
        std::string id;                 // changes when the device comes back on another USB port
        const std::string name;
        std::unique_ptr<juce::MidiInput> input;
        bool present = true, wasPresent = false;
        std::atomic<bool> lost{false};
        HeldKeys held;                  // under Impl::mutex
    };

    explicit Impl(MidiHub& h) : owner(h) {
        // Programs without a message loop (small tools, some tests) can still inject().
        if (!juce::MessageManager::getInstanceWithoutCreating()) return;
        connection = juce::MidiDeviceListConnection::make([this] { refresh(); });
        refresh();
    }

    ~Impl() override {
        stopTimer();
        connection.reset();
        devices.clear();
    }

    // ---- Message thread
    // Brings everything in line with what is plugged in and switched on. `changed`: something else has changed in inputs().
    void refresh(bool changed = false) {
        for (auto& d : devices) d->wasPresent = std::exchange(d->present, false);
        std::vector<std::pair<std::string, std::string>> unknown;       // id, name
        for (const auto& info : juce::MidiInput::getAvailableDevices()) {
            const auto id = fromJuce(info.identifier);
            const auto it = std::find_if(devices.begin(), devices.end(), [&](const auto& d) { return d->id == id; });
            if (it != devices.end()) (*it)->present = true;
            else unknown.emplace_back(id, fromJuce(info.name));
        }
        for (auto& [id, name] : unknown) {
            // Windows identifies a keyboard by the socket it is plugged into. In another one it is still the
            // same to the user, so it takes the place of an absent device with its name.
            const auto it = std::find_if(devices.begin(), devices.end(), [&name = name](const auto& d) { return !d->present && d->name == name; });
            if (it == devices.end()) {
                devices.push_back(std::make_unique<Device>(*this, static_cast<int>(devices.size()), id, name));
                continue;
            }
            shut(**it);
            (*it)->id = id;
            (*it)->present = true;
            changed = true;
        }
        bool retry = false;
        for (auto& d : devices) {
            const bool wasOpen = d->input != nullptr;
            if (!d->present || d->lost || disabled.count(d->id) > 0) shut(*d);
            if (d->present && disabled.count(d->id) == 0) {
                d->open();
                retry |= d->input == nullptr;
            }
            changed |= d->present != d->wasPresent || wasOpen != (d->input != nullptr);
        }
        if (retry) startTimer(kRetryMs);
        else stopTimer();
        // One that was lost in the meantime has started the timer, too.
        if (std::any_of(devices.begin(), devices.end(), [](const auto& d) { return d->input && d->lost; })) startTimer(kLostMs);
        if (changed) owner.devicesChanged();
    }

    void shut(Device& d) {
        if (!d.input) return;
        d.close();
        d.lost = false;
        release(d);
    }

    void timerCallback() override { refresh(); }

    // Lets go of everything a closed device was holding.
    void release(Device& d) {
        const auto held = [&] { const std::lock_guard lock(mutex); return d.held; }();
        const double time = now();
        for (std::size_t c = 0; c < 16; ++c) {
            Event e;
            e.type = Event::Type::noteOff;
            e.channel = static_cast<std::uint8_t>(c);
            for (std::size_t p = 0; p < 128; ++p) {
                if (!held.down[c][p]) continue;
                e.pitch = static_cast<std::uint8_t>(p);
                deliver(e, time, d.index, d.held);
            }
            if (!held.pedal[c]) continue;
            e.type = Event::Type::control;
            e.pitch = 64;
            deliver(e, time, d.index, d.held);
        }
    }

    // ---- Any thread
    void deliver(Event e, double time, int device, HeldKeys& held) {
        // One message at a time: the engine's queue has room for a single producer, but every device may call
        // on a thread of its own. The lock also means that a removed sink is not running any more.
        const std::lock_guard lock(mutex);
        e.frame = 0;
        track(e, held);
        if (e.type == Event::Type::control) {
            Packed p{static_cast<std::int16_t>(device), static_cast<std::uint8_t>(e.channel | kUsed), e.pitch, e.value};
            std::uint64_t bits = 0;
            std::memcpy(&bits, &p, sizeof(bits));
            controller.store(bits, std::memory_order_release);
        }
        activity.fetch_add(1, std::memory_order_relaxed);
        if (e.type == Event::Type::control && filter && filter({device, e.channel, e.pitch, e.value})) return;
        if (sink) sink({e, time, device});
    }

    void track(const Event& e, HeldKeys& held) noexcept {
        const std::size_t channel = e.channel & 0x0f, pitch = e.pitch & 0x7f;
        const auto set = [&](std::size_t c, std::size_t p, bool on) {
            if (std::exchange(held.down[c][p], on) != on) keys[p].fetch_add(on ? 1 : -1, std::memory_order_relaxed);
        };
        switch (e.type) {
            case Event::Type::noteOn: set(channel, pitch, true); break;
            case Event::Type::noteOff: set(channel, pitch, false); break;
            case Event::Type::allNotesOff:
            case Event::Type::allSoundOff:
                for (std::size_t p = 0; p < 128; ++p) set(channel, p, false);
                break;
            case Event::Type::control:
                if (pitch == 64) held.pedal[channel] = e.value >= 0.5f;
                break;
            case Event::Type::pitchBend:
            case Event::Type::pressure: break;
        }
    }

    // The last controller fits into 64 bits, so that it can be taken without a lock.
    struct Packed { std::int16_t device; std::uint8_t channel; std::uint8_t number; float value; };
    static_assert(sizeof(Packed) == sizeof(std::uint64_t));
    static constexpr int kUsed = 0x80;

    MidiHub& owner;
    std::mutex mutex;
    std::function<void(const LiveMidi&)> sink;
    std::function<bool(const Controller&)> filter;
    std::vector<std::unique_ptr<Device>> devices;       // message thread
    std::set<std::string> disabled;                     // ids, also of devices that are not there
    HeldKeys injected;
    std::array<std::atomic<int>, 128> keys{};
    std::atomic<std::uint32_t> activity{0};
    std::atomic<std::uint64_t> controller{0};
    juce::MidiDeviceListConnection connection;
};

MidiHub::MidiHub() : impl_(std::make_unique<Impl>(*this)) {}
MidiHub::~MidiHub() = default;

std::vector<MidiInputInfo> MidiHub::inputs() const {
    std::vector<MidiInputInfo> out;
    for (const auto& d : impl_->devices) out.push_back({d->id, d->name, impl_->disabled.count(d->id) == 0, d->present});
    return out;
}

void MidiHub::setEnabled(const std::string& id, bool enabled) {
    if (enabled ? impl_->disabled.erase(id) == 0 : !impl_->disabled.insert(id).second) return;
    const bool listed = std::any_of(impl_->devices.begin(), impl_->devices.end(), [&](const auto& d) { return d->id == id; });
    if (juce::MessageManager::getInstanceWithoutCreating()) impl_->refresh(listed);
}

void MidiHub::setSink(std::function<void(const LiveMidi&)> sink) {
    const std::lock_guard lock(impl_->mutex);
    impl_->sink = std::move(sink);
}

void MidiHub::setControllerFilter(std::function<bool(const Controller&)> filter) {
    const std::lock_guard lock(impl_->mutex);
    impl_->filter = std::move(filter);
}

void MidiHub::inject(Event event) { impl_->deliver(event, now(), -1, impl_->injected); }

bool MidiHub::isKeyDown(int pitch) const noexcept { return pitch >= 0 && pitch < 128 && impl_->keys[static_cast<std::size_t>(pitch)].load(std::memory_order_relaxed) > 0; }

std::uint32_t MidiHub::activity() const noexcept { return impl_->activity.load(std::memory_order_relaxed); }

std::optional<MidiHub::Controller> MidiHub::takeLastController() noexcept {
    const auto bits = impl_->controller.exchange(0, std::memory_order_acquire);
    if (bits == 0) return std::nullopt;
    Impl::Packed p{};
    std::memcpy(&p, &bits, sizeof(p));
    return Controller{p.device, p.channel & 0x0f, p.number, p.value};
}

}  // namespace bitlody
