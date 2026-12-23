#pragma once
// Notes and controllers: the compiled timeline of a track, and the player that turns it (and live input)
// into device events while making sure that every note that starts also ends.
#include "devices/Device.h"
#include "engine/graph/Transport.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace bitlody::engine {

struct PlayNote {
    std::int64_t start = 0, end = 0;        // song frames, end > start
    Tick tick = 0;                          // where it is written, before swing
    std::uint32_t id = 0, clip = 0;
    std::uint8_t pitch = 60, velocity = 100, chance = 100;
};

struct PlayControl {
    std::int64_t frame = 0;
    float value = 0.0f;                     // as in Event
};

// All events of a track, immutable. Sorted by time.
struct NoteTimeline {
    struct Lane {                           // one controller
        int kind = 0;                       // see ControlPoint::kind
        std::vector<PlayControl> points;
    };
    std::vector<PlayNote> notes;
    std::vector<std::int64_t> reach;        // reach[i]: latest end among notes[0..i], to find what covers a position
    std::vector<Lane> lanes;
};

// Applies clip windows, loops, swing and tempo. Null when there is nothing to play. A clip begins with the
// controller values it has at its start, and with neutral ones where it has none, so that clips do not
// influence each other; pedals are lifted at the end of a clip.
std::shared_ptr<const NoteTimeline> compileNotes(const Track& track, const SongTime& time, double swing);

// Whether a note with a chance below 100 plays. The same note in the same pass always gives the same answer.
bool chanceAllows(const PlayNote& note, std::uint32_t pass) noexcept;

inline constexpr int kControlKinds = 130;   // 0..127 controllers, then ControlPoint::pitchBend and pressure
float neutralControl(int kind) noexcept;    // the resting value of a controller, as in Event

// ----------------------------------------------------------------------------------------- live input
struct LiveEvent {
    static constexpr std::uint32_t kByRouting = 0, kReleaseAuditioned = 0xffffffffu, kReleaseLive = 0xfffffffeu;
    Event event;                            // frame: offset in the audio callback
    int device = -1;                        // index into MidiHub::inputs(), -1 = computer keyboard, screen keyboard, API
    std::uint32_t track = kByRouting;       // a track id: only for this track (auditioning), or one of the values above
    bool toFocus = true;                    // the track with the keyboard focus hears it, armed or not
};

struct LiveRouting {
    std::uint32_t track = 0;                // own id
    bool armed = false;
    int device = kAnyDevice;                // index, kAnyDevice or kNoDevice (chosen input is not connected)
    int channel = 0;                        // 0 = all, 1..16
    static constexpr int kAnyDevice = -2, kNoDevice = -3;

    bool accepts(const LiveEvent& e, std::uint32_t focus) const noexcept {
        if (e.track != LiveEvent::kByRouting) return false;
        if (e.toFocus && focus == track) return true;
        return armed && (device == kAnyDevice || device == e.device) && (channel == 0 || channel == e.event.channel + 1);
    }
};

// ------------------------------------------------------------------------------------------- playing
class NotePlayer {
public:
    // Writes the timeline's events for one segment. chase: also start notes that began before a jump.
    // Returns the number of notes started.
    int play(const NoteTimeline* timeline, const Segment& segment, bool chase, EventBuffer& out) noexcept;

    // Adds live events with frames in [from, from + frames) of the callback. Returns the notes started.
    int live(const LiveRouting& routing, const LiveEvent* events, int count, std::uint32_t focus, int from, int frames, EventBuffer& out) noexcept;

    // The timeline changed: keeps notes sounding that still cover `position`, ends the others with the
    // next segment.
    void adopt(const NoteTimeline* timeline, std::int64_t position) noexcept;

    void forget() noexcept;                 // everything was silenced by other means
    void resendControls() noexcept { resync_ = true; }
    bool idle() const noexcept { return soundingCount_ == 0 && heldCount_ == 0; }

private:
    struct Sounding { std::int64_t end; std::uint32_t id, clip; std::uint8_t pitch; };
    static constexpr int kMaxSounding = 512;

    void start(const PlayNote& note, const Segment& segment, EventBuffer& out) noexcept;
    void sync(const NoteTimeline* timeline, std::int64_t position, EventBuffer& out) noexcept;
    void sendControl(int kind, float value, int frame, EventBuffer& out) noexcept;

    std::array<Sounding, kMaxSounding> sounding_{};
    int soundingCount_ = 0;
    std::array<float, kControlKinds> sent_ = restingControls();     // what the timeline sent last
    static std::array<float, kControlKinds> restingControls() noexcept;
    bool resync_ = false, wasPlaying_ = false;

    // Keys that are down right now, so that the release reaches this track even when the routing changed.
    // One voice per key: pressing a key that is already down starts it again.
    using Keys = std::array<bool, 128>;
    void releaseKeys(Keys& keys, int frame, EventBuffer& out) noexcept;
    Keys held_{}, auditioned_{};
    int heldCount_ = 0;
    std::array<bool, kControlKinds> touched_{};                     // live pedals and wheels away from neutral
};

}  // namespace bitlody::engine
