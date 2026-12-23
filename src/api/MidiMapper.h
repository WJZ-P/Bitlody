#pragma once
// Knobs, faders and pads of MIDI controllers that drive parameters of the song ("MIDI learn"). The
// mappings are part of the song (Project::midiMap). What the hands do is written into the song like any
// other edit, so the knobs on the screen follow, and one movement is one undo step.
//
// To let the user map a parameter call learn(): the next controller that moves gets it. Message thread
// only, except for receive().
#include "core/Document.h"
#include "core/Signal.h"
#include "host/MidiHub.h"

#include <juce_events/juce_events.h>

#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace bitlody {

class Session;

class MidiMapper final : private juce::AsyncUpdater, private juce::Timer {
public:
    // When the hardware stands somewhere else than the knob on the screen, nothing happens until it passes the
    // value ("pickup"), so that nothing jumps. The setting "midi.takeover" = "jump" makes the value jump.
    explicit MidiMapper(Session& session);
    ~MidiMapper() override;

    struct Target {
        TrackId track;              // owner of the parameter, also for device parameters
        ParamRef param;
        friend bool operator==(const Target& a, const Target& b) { return a.track == b.track && a.param == b.param; }
    };

    // ---- Learning
    void learn(Target target);                          // ends with the first controller that moves, or stopLearning()
    void stopLearning();
    const std::optional<Target>& learning() const noexcept { return learning_; }
    Signal<const MidiMapping&> learned;                 // a new mapping is in the song

    // ---- Mappings
    const MidiMapping* find(const Target& target) const noexcept;
    // Adds a mapping. It replaces what this controller did before and whatever drove this parameter.
    Result<void> map(const MidiMapping& mapping, const Actor& actor = Actor::user());
    static void put(Project& project, const MidiMapping& mapping);      // the same inside of an edit; the target must exist
    Result<void> unmap(const Target& target, const Actor& actor = Actor::user());

    // Where the hardware stands (0..1 of the parameter) while it still has to be picked up; for a small mark
    // next to the knob. Null when it is in charge, or has not moved yet.
    std::optional<double> waitingAt(const Target& target) const noexcept;

    Signal<> changed;                                   // learning started or ended, or a waiting mark has moved

    // MIDI thread, for every controller message. True: it belongs to a parameter (or to learning), so
    // instruments must not get it as well.
    bool receive(const MidiHub::Controller& controller);

private:
    // The hardware side of one mapping.
    struct Hand {
        Target target;
        std::optional<double> position;                 // last one, 0..1 of the parameter
        std::optional<double> written;                  // what we last put into the song, 0..1
        bool waiting = false;
        bool pressed = false;                           // for switches
    };
    struct Route { int device, channel, controller; };  // -1 device, 0 channel: any

    void handleAsyncUpdate() override;
    void timerCallback() override;
    void updateRoutes();
    bool matches(const MidiMapping& mapping, const MidiHub::Controller& c) const;
    int deviceIndex(const std::string& name) const;     // -1 when it is not connected: then every device counts
    void finishLearning(const MidiHub::Controller& c);
    void apply(const MidiMapping& mapping, const MidiHub::Controller& c);
    Hand& hand(const Target& target);
    const Hand* findHand(const Target& target) const noexcept;

    Session& session_;
    std::optional<Target> learning_;
    std::vector<Hand> hands_;
    std::string gesture_;                               // merge key of the movement that is going on
    std::vector<Connection> connections_;

    std::mutex mutex_;                                  // guards what follows, shared with the MIDI thread
    std::vector<Route> routes_;
    std::vector<MidiHub::Controller> moved_;            // not yet handled, oldest first
    bool listening_ = false;                            // learning
};

}  // namespace bitlody
