#pragma once
// MIDI hardware: keyboards and controllers. Devices are opened automatically and may come and go.
#include "core/Model.h"
#include "core/Signal.h"
#include "devices/Device.h"

#include <juce_audio_devices/juce_audio_devices.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace bitlody {

struct MidiInputInfo {
    std::string id, name;
    bool enabled = true;        // user can switch single devices off
    bool connected = true;
};

// One incoming message, already decoded.
struct LiveMidi {
    Event event;                // frame is 0; the engine assigns it from `time`
    double time = 0.0;          // seconds on juce::Time::getMillisecondCounterHiRes() * 0.001
    int device = 0;             // index into inputs(), -1 = computer keyboard, on-screen keyboard or API
};

class MidiHub {
public:
    MidiHub();
    ~MidiHub();

    std::vector<MidiInputInfo> inputs() const;                  // message thread
    void setEnabled(const std::string& id, bool enabled);
    Signal<> devicesChanged;                                    // message thread

    // Receives every message on the MIDI thread; must be quick and lock-free. Set once by the engine.
    void setSink(std::function<void(const LiveMidi&)> sink);
    // Injects a message as if it came from a device (computer keyboard, screen keyboard, API, tests).
    void inject(Event event);

    // For the UI, any thread: which keys are down now, and a counter that changes with every message.
    bool isKeyDown(int pitch) const noexcept;
    std::uint32_t activity() const noexcept;
    // Last controller that moved, for "MIDI learn": device index, channel, CC number. Cleared by reading.
    struct Controller { int device = 0, channel = 0, number = 0; float value = 0; };
    std::optional<Controller> takeLastController() noexcept;
    // Sees every controller message before the sink, on the MIDI thread. When it returns true the message is
    // used up and the sink does not get it: a knob that drives a parameter must not turn the modulation wheel
    // of the instrument as well. Setting it waits for a call that is running.
    void setControllerFilter(std::function<bool(const Controller&)> filter);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace bitlody
