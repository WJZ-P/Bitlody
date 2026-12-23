#pragma once
// The audio engine. Follows a Document: whenever the song changes it updates the running graph
// without interrupting the sound. All public functions are message-thread only unless noted.
#include "core/Document.h"
#include "core/TempoMap.h"
#include "devices/Device.h"
#include "engine/MediaPool.h"
#include "host/MidiHub.h"
#include "host/PluginHost.h"

#include <juce_audio_devices/juce_audio_devices.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody {

struct TransportInfo {
    bool playing = false;
    bool recording = false;
    int countIn = 0;                    // beats left before playback starts, 0 = not counting
    double tick = 0.0;                  // what is heard right now (output latency taken into account)
    double seconds = 0.0;
    double bpm = 120.0;
};

struct MeterReading {                   // linear; peaks fall back smoothly on the engine side
    float peakL = 0, peakR = 0;
    float rmsL = 0, rmsR = 0;
};

enum class DeviceState { ready, loading, missing, failed };
struct DeviceStatus {
    DeviceState state = DeviceState::ready;
    std::string message;                // for missing and failed
};

struct EngineSettings {
    bool metronome = false;
    double metronomeDb = -9.0;
    int countInBars = 0;                // before recording
    bool followComputerKeyboard = true;
    int workerThreads = -1;             // -1 = automatic
    bool chaseNotes = false;            // starting in the middle of a long note plays the rest of it
};

// ------------------------------------------------------------------------------- offline rendering
struct RenderRequest {
    ProjectPtr project;                 // null = current song
    Tick start = 0;
    Tick end = 0;                       // 0 = end of the last clip
    double tailSeconds = 2.0;           // extra time for reverbs; trailing silence is trimmed
    double sampleRate = 48000.0;
    std::vector<TrackId> only;          // empty = everything; otherwise just these tracks (through their groups and the master)
    bool stems = false;                 // one result per track that has no parent group, besides the mix
    bool useLoopRange = false;          // replace start/end with the loop range
};

struct RenderResult {
    AudioData mix;
    std::vector<std::pair<std::string, AudioData>> stems;   // track name, audio
    std::vector<std::string> warnings;                      // e.g. plug-ins that could not be loaded
    std::vector<std::string> warningsZh;                    // the same in Chinese, one for one
    double elapsedSeconds = 0.0;
};

class RenderJob {
public:
    std::atomic<float> progress{0.0f};  // 0..1
    std::atomic<bool> cancelled{false}; // set to stop early
};

// ------------------------------------------------------------------------------------------ engine
class Engine {
public:
    struct Options {
        juce::File settingsDir;         // device setup, plug-in catalog
        juce::File scannerProgram;      // see PluginHost
        bool openAudioDevice = true;    // false: headless; call pump() to advance time
        // For tests: other devices than builtinDevices(), and plug-ins that are not installed. `devices` must
        // outlive the engine; createPlugin has the meaning of PluginHost::create().
        const std::vector<DeviceSpec>* devices = nullptr;
        std::function<void(const PluginRef&, double sampleRate, int maxFrames, std::function<void(Result<std::unique_ptr<PluginProcessor>>)>)> createPlugin;
    };
    Engine(Document& document, Options options);
    ~Engine();

    MediaPool& media() noexcept;
    PluginHost& plugins() noexcept;
    MidiHub& midi() noexcept;
    juce::AudioDeviceManager& audioDevices() noexcept;
    std::string audioError() const;     // empty when the output works
    std::string inputError() const;     // the same for the audio inputs, which are opened when a track is armed
    Signal<const std::string&> problem; // something went wrong in the background, such as a recording: tell the user

    EngineSettings settings() const;
    void setSettings(const EngineSettings& settings);

    // ---- Transport
    TransportInfo transport() const noexcept;       // any thread, lock-free
    void play();
    void playFrom(Tick tick);
    void stop();                                    // stays where it is
    void stopAndReturn();                           // back to where play was pressed
    void setPosition(Tick tick);
    void record();                                  // plays and records every armed track; stop() ends it and adds the clips to the song
    void panic();                                   // all sound off everywhere

    // ---- Live input. The focused track receives notes from keyboards even when it is not armed.
    void setKeyboardFocus(TrackId track);
    TrackId keyboardFocus() const noexcept;
    void auditionNote(TrackId track, int pitch, int velocity, bool on);     // velocity 1..127
    void auditionNotesOff();
    void previewFile(const juce::File& file, double gainDb = -6.0);         // plays a file outside the song
    void stopPreview();
    bool isPreviewing() const noexcept;

    // ---- Metering, any thread
    MeterReading meter(TrackId track) const noexcept;
    MeterReading masterMeter() const noexcept;
    const ScopeBuffer& masterScope() const noexcept;
    double cpuLoad() const noexcept;                // 0..1 of the time available per block
    int dropouts() const noexcept;
    double sampleRate() const noexcept;
    int blockSize() const noexcept;
    double latencyMs() const noexcept;              // output latency including the graph
    // Counts note-ons per track, so the UI can flash exactly when a note sounds.
    std::uint32_t noteCounter(TrackId track) const noexcept;

    // ---- Devices of the song
    DeviceStatus deviceStatus(DeviceId device) const;
    std::vector<ParamSpec> deviceParams(DeviceId device) const;             // built-in or plug-in; empty while loading
    double paramValue(DeviceId device, const std::string& param) const;     // live value including automation
    std::string paramText(DeviceId device, const std::string& param, double value) const;
    std::shared_ptr<const DeviceVisuals> visuals(DeviceId device) const;    // null when unknown
    PluginProcessor* plugin(DeviceId device) const;                         // null for built-in devices and while loading
    // Writes the current state of all plug-ins into the song (before saving). Not an undo step.
    void capturePluginStates();
    Signal<DeviceId> deviceChanged;                                         // status, parameter list or latency changed

    // ---- Rendering in the background with its own copy of all devices; playback is not disturbed.
    // `done` runs on the message thread.
    std::shared_ptr<RenderJob> render(RenderRequest request, std::function<void(Result<RenderResult>)> done);

    // Headless operation and tests: processes `frames` samples as the audio device would.
    void pump(int frames, float* left = nullptr, float* right = nullptr);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace bitlody
