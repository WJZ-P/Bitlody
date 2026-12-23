#pragma once
// Turns what is played during a recording into notes, controller curves and audio clips. Notes appear in the
// song as soon as their key is released, audio when the recording ends; all of it is one undo step.
// Message thread only.
#include "core/Document.h"
#include "engine/MediaPool.h"
#include "engine/live/Take.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::engine {

class Recorder {
public:
    Recorder(Document& document, MediaPool& media) : document_(document), media_(media), info_("") {}
    ~Recorder() { abort(); }

    // Something went wrong that the user has to know, in plain words.
    std::function<void(const std::string&)> problem;

    // Gets ready to record all armed tracks, or the instrument with the keyboard focus when none is armed. The
    // audio thread has to be given the result. Null when there is nothing that could be recorded.
    // tick: where recording begins; inputs: number of audio inputs that are open.
    Take* begin(double tick, double sampleRate, int inputs, TrackId focus);
    bool active() const noexcept { return take_ != nullptr; }
    // Adds what has been played so far. To be called often.
    void poll();
    // Ends the recording and adds the rest; or forgets the rest. The audio thread must have let go of the take.
    void finish();
    void abort();

private:
    struct Controller { Tick at = 0; std::uint32_t pass = 0; int kind = 0, value = 0; };
    struct Held { Tick start = 0; std::uint32_t pass = 0; int velocity = 100; Tick shift = 0; };
    struct Trace { ClipId clip; std::uint32_t pass = 0; Tick at = 0, position = 0; };       // where a controller was recorded last
    struct Part {                                   // what is recorded on one track
        TrackId track;
        ClipId clip;                                // made by this recording
        std::map<int, Held> held;                   // keys that are down
        std::vector<Note> notes;                    // finished, with positions in the song
        std::vector<Controller> controllers;        // the same
        std::map<int, Trace> traces;                // by kind of controller
    };

    void receive(const Take::Message& m);
    void release(Part& part, int pitch, const Take::Moment& at);
    Tick written(double tick) const;                // undoes the swing that playback will add
    void commit();
    void place(Project& project, Part& part) const;
    ClipId clipFor(Project& project, Part& part, const Note& note) const;
    void addAudio(Project& project, TrackId track, const Media& media, const std::vector<Take::Pass>& passes) const;
    void close();

    Document& document_;
    MediaPool& media_;
    std::unique_ptr<Take> take_;
    std::vector<Part> parts_;
    double start_ = 0.0;                            // tick
    EditInfo info_;
    int count_ = 0;                                 // recordings so far
};

}  // namespace bitlody::engine
