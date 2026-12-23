#pragma once
// What the status bar says about the world outside: the audio device, MIDI keyboards and the AIs that are connected.
// read...() asks the engine and the server; ...Look() turns the answer into words, so that both can be tested alone.
#include "ui/UiContext.h"
#include "ui/controls/Control.h"
#include "ui/statusbar/StatusItem.h"

#include <string>
#include <vector>

namespace bitlody::ui::statusbar {

struct AudioFacts {
    bool wanted = true;                 // false: this program runs without a sound card
    std::string driver, device;         // "ASIO", "Focusrite USB ASIO"; both empty when nothing is open
    std::string error;
    double sampleRate = 0.0, latencyMs = 0.0;
    int blockSize = 0;
    int dropouts = 0;                   // since the program was started
    friend bool operator==(const AudioFacts& a, const AudioFacts& b) {
        return a.wanted == b.wanted && a.driver == b.driver && a.device == b.device && a.error == b.error && a.sampleRate == b.sampleRate && a.latencyMs == b.latencyMs && a.blockSize == b.blockSize && a.dropouts == b.dropouts;
    }
};
AudioFacts readAudio(UiContext& ui);
StatusItem::Look audioLook(const UiContext& ui, const AudioFacts& audio, int recentDropouts);
Caption audioTip(const AudioFacts& audio);

struct MidiFacts {
    std::vector<std::string> devices;   // those that are connected and switched on
    int off = 0;                        // connected, but switched off by the user
    friend bool operator==(const MidiFacts& a, const MidiFacts& b) { return a.devices == b.devices && a.off == b.off; }
};
MidiFacts readMidi(UiContext& ui);
StatusItem::Look midiLook(const UiContext& ui, const MidiFacts& midi);
Caption midiTip(const MidiFacts& midi);

struct AiFacts {
    enum class Server { off, starting, failed, running } server = Server::off;
    int port = 0;
    std::string url, problem;
    std::vector<std::string> clients;   // every name once, the one that was active last comes first
    friend bool operator==(const AiFacts& a, const AiFacts& b) { return a.server == b.server && a.port == b.port && a.url == b.url && a.problem == b.problem && a.clients == b.clients; }
};
AiFacts readAi(UiContext& ui);
StatusItem::Look aiLook(const UiContext& ui, const AiFacts& ai);
Caption aiTip(const AiFacts& ai);

}  // namespace bitlody::ui::statusbar
