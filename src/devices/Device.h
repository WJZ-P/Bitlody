#pragma once
// The contract between the engine and everything that makes or changes sound: built-in instruments,
// note effects and audio effects implement DeviceProcessor, hosted plug-ins are wrapped in one.
#include "core/Json.h"
#include "core/Model.h"
#include "devices/Param.h"
#include "dsp/AudioData.h"
#include "dsp/Realtime.h"

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace bitlody {

// ------------------------------------------------------------------------------------------ events
struct Event {
    enum class Type : std::uint8_t {
        noteOn,         // pitch, value = velocity 0..1, noteId
        noteOff,        // pitch, noteId
        control,        // pitch = CC number, value 0..1
        pitchBend,      // value -1..1
        pressure,       // value 0..1
        allNotesOff,    // release everything that sounds
        allSoundOff     // silence immediately
    };
    Type type = Type::noteOn;
    std::uint8_t pitch = 60;
    std::uint8_t channel = 0;           // 0..15
    std::int32_t frame = 0;             // offset within the block
    float value = 0.0f;
    std::uint32_t noteId = 0;           // NoteId from the song, 0 for live input. Matches noteOff to noteOn
};

// Events of one block, sorted by frame. Fixed capacity: when full, further events are dropped, except
// that note-offs replace the newest note-on so that notes never hang.
class EventBuffer {
public:
    static constexpr int kCapacity = 1024;
    void clear() noexcept { size_ = 0; }
    int size() const noexcept { return size_; }
    bool empty() const noexcept { return size_ == 0; }
    const Event& operator[](int i) const noexcept { return items_[static_cast<std::size_t>(i)]; }
    Event& operator[](int i) noexcept { return items_[static_cast<std::size_t>(i)]; }
    const Event* begin() const noexcept { return items_.data(); }
    const Event* end() const noexcept { return items_.data() + size_; }

    bool add(const Event& e) noexcept {
        if (size_ == kCapacity) {
            if (e.type == Event::Type::noteOn || e.type == Event::Type::control || e.type == Event::Type::pressure || e.type == Event::Type::pitchBend) return false;
            int victim = size_ - 1;
            while (victim > 0 && items_[static_cast<std::size_t>(victim)].type != Event::Type::noteOn) --victim;
            for (int i = victim; i + 1 < size_; ++i) items_[static_cast<std::size_t>(i)] = items_[static_cast<std::size_t>(i + 1)];
            --size_;
        }
        // Stable insertion: after events with the same frame. Nearly always appends.
        int i = size_++;
        while (i > 0 && items_[static_cast<std::size_t>(i - 1)].frame > e.frame) {
            items_[static_cast<std::size_t>(i)] = items_[static_cast<std::size_t>(i - 1)];
            --i;
        }
        items_[static_cast<std::size_t>(i)] = e;
        return true;
    }

private:
    std::array<Event, kCapacity> items_{};
    int size_ = 0;
};

// -------------------------------------------------------------------------------------- processing
struct ProcessInfo {
    int frames = 0;
    double sampleRate = 48000.0;
    double bpm = 120.0;
    double beat = 0.0;                  // song position at the first frame, in quarter notes
    bool playing = false;
    bool offline = false;               // rendering to a file: quality over speed
    const float* sidechainL = nullptr;  // audio of the track named in the device state as "sidechain"; may be null
    const float* sidechainR = nullptr;
};

// What the UI may show about a running device. Written by the audio thread, read by the UI.
struct DeviceVisuals {
    std::atomic<float> peakL{0}, peakR{0};       // output level of the last block, linear
    std::atomic<float> reductionDb{0};           // gain reduction of dynamics processors, >= 0
    std::atomic<int> voices{0};
    std::array<std::atomic<float>, 16> values{}; // meaning is documented in the source of the device
    ScopeBuffer output;                          // mono mix of the output
};

// Gives devices access to audio files while loading state (never from process()).
struct DeviceHost {
    std::function<AudioDataPtr(MediaId)> loadMedia;             // null when missing
    std::function<AudioDataPtr(const std::string& path)> loadFile;
    std::function<void(const std::string& message)> report;     // shown to the user, e.g. "sample not found"
};

class DeviceProcessor {
public:
    virtual ~DeviceProcessor() = default;

    // ---- Called while no audio is running through the device.
    virtual void prepare(double sampleRate, int maxFrames) = 0;

    // ---- Any normal thread. Applies the JSON state of the model (see DeviceSpec::stateHelp). May
    // allocate and read files; must hand the result to the audio thread without blocking it (Handover).
    virtual void setState(const Json& /*state*/, const DeviceHost& /*host*/) {}

    // ---- Audio thread.
    // Index into DeviceSpec::params, plain unit. Called before process(); smooth what would click.
    virtual void setParam(int index, float value) = 0;
    // Stop all sound at once and forget all history (delay lines, envelopes).
    virtual void reset() noexcept = 0;
    // Processes `frames` samples in place. Instruments ADD nothing: they overwrite left/right.
    // Note effects rewrite `events` and leave the audio alone.
    virtual void process(const ProcessInfo& info, EventBuffer& events, float* left, float* right) noexcept = 0;

    // ---- Any thread
    virtual int latency() const noexcept { return 0; }          // frames of delay added by the device
    virtual double tailSeconds() const noexcept { return 0.0; } // sound after the last note or input

    DeviceVisuals visuals;
};

// ------------------------------------------------------------------------------------- description
enum class DeviceKind { instrument, noteEffect, audioEffect };

struct DevicePreset {
    std::string name, nameZh;
    std::string category, categoryZh;            // "Lead" / "主音"
    std::map<std::string, double> params;        // only what differs from the defaults
    Json state;                                  // null when unused
};

struct DeviceSpec {
    std::string type;                            // stable id stored in songs, e.g. "chip"
    std::string name, nameZh;
    DeviceKind kind = DeviceKind::audioEffect;
    std::string category, categoryZh;            // browser folder, e.g. "Synth", "Dynamics"
    std::string icon;                            // sprite name
    std::string help;                            // what it is good for, 1-3 sentences, read by AIs
    std::vector<ParamSpec> params;
    std::vector<DevicePreset> presets;           // the first one is what a new device starts with (may be the defaults)
    std::string stateHelp;                       // documents the JSON state, empty when there is none
    // Names of the notes for drum machines ("36": "Kick"), used by the step grid. Null for the rest.
    std::function<std::vector<std::pair<int, std::string>>(const Json& state)> noteNames;
    std::function<std::unique_ptr<DeviceProcessor>()> create;

    int paramIndex(std::string_view id) const noexcept {
        for (std::size_t i = 0; i < params.size(); ++i)
            if (params[i].id == id) return static_cast<int>(i);
        return -1;
    }
};

// All built-in devices. Immutable after the first call; thread safe. Defined in the engine module, which
// knows every device library; code below it receives specs as arguments.
const std::vector<DeviceSpec>& builtinDevices();
const DeviceSpec* findDeviceSpec(std::string_view type) noexcept;

// A model Device with the defaults of a spec (or of one of its presets). The caller assigns the id.
Device makeDevice(const DeviceSpec& spec, const DevicePreset* preset = nullptr);

const char* toString(DeviceKind) noexcept;   // "instrument" "note_effect" "audio_effect"

}  // namespace bitlody
