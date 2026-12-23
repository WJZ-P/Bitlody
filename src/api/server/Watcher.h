#pragma once
// Follows the session and publishes what happens to GET /events. Also notices clients that have fallen
// silent. Idle when nobody listens. Message thread only.
#include "api/server/Core.h"

#include <juce_events/juce_events.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace bitlody::server {

class Watcher final : private juce::Timer {
public:
    // `clientsChanged` is called when a client has not been heard of for some minutes.
    Watcher(CorePtr core, std::function<void()> clientsChanged);
    ~Watcher() override;

private:
    void greet(EventStream& stream);
    void timerCallback() override;
    void schedule();
    void publishSong();
    std::string labels() const;
    void publishTransport();
    Json songState() const;
    Json transportState() const;

    const CorePtr core_;
    Session& session_;
    const std::function<void()> clientsChanged_;
    // Edits that come quickly, such as a drag, are told as one.
    ProjectPtr before_;
    std::uint64_t entry_ = 0;               // the newest history entry before them
    std::string label_, by_, kind_;
    Json transport_;                        // as last told
    std::size_t clients_ = 0;
    std::vector<Connection> connections_;
};

}  // namespace bitlody::server
