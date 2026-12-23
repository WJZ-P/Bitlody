#pragma once
// A running device of the song together with the positions of its knobs. Slots live as long as the device
// stays in the song (or in a plan that is still being played); plans come and go.
#include "devices/Device.h"
#include "engine/graph/Mixing.h"
#include "host/PluginHost.h"

#include <atomic>
#include <cmath>
#include <limits>
#include <memory>
#include <vector>

namespace bitlody::engine {

class DeviceSlot {
public:
    DeviceSlot(const DeviceSpec& spec, std::unique_ptr<DeviceProcessor> processor) : spec_(&spec), processor_(std::move(processor)), kind_(spec.kind) { init(); }
    explicit DeviceSlot(std::unique_ptr<PluginProcessor> plugin) : plugin_(plugin.get()), processor_(std::move(plugin)) {
        const auto& instance = plugin_->instance();
        const bool notesOnly = instance.isMidiEffect() || (instance.producesMidi() && instance.getTotalNumOutputChannels() == 0);
        kind_ = instance.getPluginDescription().isInstrument ? DeviceKind::instrument : notesOnly ? DeviceKind::noteEffect : DeviceKind::audioEffect;
        init();
    }

    DeviceProcessor& processor() const noexcept { return *processor_; }
    PluginProcessor* plugin() const noexcept { return plugin_; }          // null for built-in devices
    DeviceKind kind() const noexcept { return kind_; }
    const std::vector<ParamSpec>& params() const noexcept { return plugin_ ? plugin_->params() : spec_->params; }
    int paramIndex(std::string_view id) const noexcept { return plugin_ ? plugin_->paramIndex(id) : spec_->paramIndex(id); }
    int latency() const noexcept { return std::max(0, processor_->latency()); }

    // ---- Message thread. A knob that was never turned leaves the parameter alone.
    void turnKnob(int index, float value) noexcept {
        auto& knob = knobs_[static_cast<std::size_t>(index)];
        if (knob.load(std::memory_order_relaxed) == value) return;
        knob.store(value, std::memory_order_relaxed);
        moved_.store(true, std::memory_order_release);
    }
    // The device already has this value, because the user changed it in the plug-in's own window.
    void acceptKnob(int index, float value) noexcept {
        knobs_[static_cast<std::size_t>(index)].store(value, std::memory_order_relaxed);
        live_[static_cast<std::size_t>(index)].store(value, std::memory_order_relaxed);
    }
    void resendKnobs() noexcept { moved_.store(true, std::memory_order_release); }
    // The device was given other settings as a whole: nothing is known about its parameters.
    void forgetKnobs() noexcept {
        for (int i = 0; i < count_; ++i) acceptKnob(i, std::numeric_limits<float>::quiet_NaN());
    }

    // ---- Any thread. What the device uses right now; NaN when it was never set.
    float liveValue(int index) const noexcept { return live_[static_cast<std::size_t>(index)].load(std::memory_order_relaxed); }
    float knobValue(int index) const noexcept { return knobs_[static_cast<std::size_t>(index)].load(std::memory_order_relaxed); }

    // ---- Audio thread, or any thread while no audio runs through the device.
    void set(int index, float value) noexcept {
        auto& live = live_[static_cast<std::size_t>(index)];
        if (live.load(std::memory_order_relaxed) == value) return;
        live.store(value, std::memory_order_relaxed);
        processor_->setParam(index, value);
    }
    // Passes knob movements on. isAutomated(index): the knob has no say at the moment.
    template <class Fn>
    void followKnobs(Fn&& isAutomated) noexcept {
        if (!moved_.load(std::memory_order_relaxed) || !moved_.exchange(false, std::memory_order_acquire)) return;
        for (int i = 0; i < count_; ++i) {
            const float v = knobValue(i);
            if (!std::isnan(v) && v != liveValue(i) && !isAutomated(i)) set(i, v);
        }
    }
    // The device lost its settings (prepare() was called): everything is sent again.
    void forgetValues() noexcept {
        for (int i = 0; i < count_; ++i) live_[static_cast<std::size_t>(i)].store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_relaxed);
        resendKnobs();
    }

    // Audio thread only.
    GainRamp presence;                      // 0 = bypassed, fades when the device is switched
    bool started = false;                   // has been part of a plan
    CompDelay* mainLine = nullptr;          // delay lines in use, see DelayPlan
    CompDelay* sideLine = nullptr;

private:
    void init() {
        count_ = static_cast<int>(params().size());
        const auto n = static_cast<std::size_t>(std::max(1, count_));
        knobs_ = std::make_unique<std::atomic<float>[]>(n);
        live_ = std::make_unique<std::atomic<float>[]>(n);
        for (std::size_t i = 0; i < n; ++i) {
            knobs_[i].store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_relaxed);
            live_[i].store(std::numeric_limits<float>::quiet_NaN(), std::memory_order_relaxed);
        }
    }

    const DeviceSpec* spec_ = nullptr;
    PluginProcessor* plugin_ = nullptr;
    std::unique_ptr<DeviceProcessor> processor_;
    DeviceKind kind_ = DeviceKind::audioEffect;
    int count_ = 0;
    std::unique_ptr<std::atomic<float>[]> knobs_, live_;
    std::atomic<bool> moved_{false};
};

}  // namespace bitlody::engine
