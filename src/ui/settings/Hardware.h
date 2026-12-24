#pragma once
// What is plugged into and installed on this computer, as the settings show it. The functions can be replaced, because tests and
// pictures need a computer that is always the same and must not touch the sound of the real one.
#include "api/Command.h"
#include "host/MidiHub.h"
#include "ui/UiContext.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui {

struct AudioState {
    std::vector<std::string> systems, outputs, inputs;      // names; inputs without "none"
    std::string system, output, input;                      // in use; empty: none
    std::vector<double> rates;                              // what the device in use can do
    std::vector<int> buffers;
    double rate = 0.0, latencyMs = 0.0, load = 0.0;
    int buffer = 0, dropouts = 0;
    bool open = false;                                      // a device is running
    bool hasPanel = false;                                  // the driver has a window of its own (ASIO)
    std::string error;                                      // why it is not running, from the system
};

struct Hardware {
    std::function<AudioState(UiContext&)> audio;            // asks for the lists as well: when a page opens or something has changed
    std::function<void(UiContext&, AudioState&)> pulse;     // only the numbers that change all the time
    std::function<CommandResult(UiContext&, const Json&)> setAudio;         // parameters of audio_device_set
    std::function<void(UiContext&)> playTest, showPanel;
    std::function<std::shared_ptr<void>(UiContext&)> listen;                // levels are only measured while somebody keeps this
    std::function<float(UiContext&, bool input)> level;     // 0..1
    std::function<std::vector<MidiInputInfo>(UiContext&)> midiInputs;
    // Writes Bitlody into the configuration of an AI program, by running "bitlody-cli setup <client> --write", which
    // keeps a copy of the file as it was. `done` gets what it had to say.
    using Done = std::function<void(bool ok, std::string text)>;
    std::function<void(UiContext&, const std::string& cli, const std::string& client, Done done)> connectClient;
    std::function<void(const std::string& address)> openPage;       // in the browser of the system
};
Hardware& hardware();

}  // namespace bitlody::ui
