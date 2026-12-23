#pragma once
// External plug-ins: finding them (in a separate process, so that a crashing plug-in cannot take the
// app down), describing them, and creating running instances. VST3 everywhere, AU on macOS, optional
// VST2/LV2 depending on the build.
#include "core/Model.h"
#include "core/Result.h"
#include "core/Signal.h"
#include "devices/Device.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bitlody {

struct PluginInfo {
    PluginRef ref;
    std::string category;                // as reported, e.g. "Fx|Delay"
    bool isInstrument = false;
    int numInputs = 0, numOutputs = 0;   // both 0 when the plug-in describes itself in a file, which leaves them out
    bool favourite = false;
    bool isNoteEffect = false;           // changes notes and makes no sound (Audio Unit MIDI processors, VST3 without audio)
};

// Where the song is, beyond what ProcessInfo says. Beats are quarter notes from the start of the song.
struct PluginTimeline {
    int meterNum = 4, meterDen = 4;
    double barStart = 0.0;               // first beat of the current bar
    bool looping = false;
    double loopStart = 0.0, loopEnd = 0.0;
    bool recording = false;
};

// A plug-in wrapped as a DeviceProcessor. Created, prepared and destroyed on the message thread.
class PluginProcessor : public DeviceProcessor {
public:
    virtual juce::AudioPluginInstance& instance() noexcept = 0;
    virtual const std::vector<ParamSpec>& params() const noexcept = 0;      // normalised 0..1; format/parse use the plug-in's own text via the functions below
    virtual int paramIndex(std::string_view id) const noexcept = 0;
    virtual double paramValue(int index) const noexcept = 0;                // current normalised value, any thread
    virtual std::string paramText(int index, double normal) const = 0;      // message thread
    virtual std::string captureState() const = 0;                           // base64, message thread
    virtual void restoreState(const std::string& base64) = 0;               // message thread
    // Fired on the message thread. edited: the user changed something in the plug-in's own window
    // (parameter index or -1 for "something else"); latencyChanged: the graph must be rebuilt.
    Signal<int> edited;
    Signal<> latencyChanged;

    // ---- Extras. Whoever does not know them loses nothing else.
    // Fired on the message thread right before the plug-in dies: windows with its editor must close now.
    Signal<> closing;
    // Names of the positions of a stepped parameter ("Sine", "Saw"...), evenly spaced over 0..1; empty for
    // continuous ones. Not in ParamSpec::choices, because a value there is an index and here it is 0..1.
    // Two positions are the exception: 0 and 1 are both, so switches do have choices.
    virtual const std::vector<std::string>& paramSteps(int /*index*/) const noexcept { static const std::vector<std::string> none; return none; }
    // The normalised value for what a person typed: "800 Hz", "Saw". Message thread.
    virtual std::optional<double> paramFromText(int /*index*/, const std::string& /*text*/) const { return std::nullopt; }
    // True: this instance renders to a file, so the plug-in may take its time. Message thread, before prepare().
    virtual void setOffline(bool /*offline*/) {}
    // Audio thread, before process(). Without it the plug-in is told neither a meter nor a loop.
    virtual void setTimeline(const PluginTimeline& /*timeline*/) noexcept {}
    // Audio thread. Switches the plug-in off with its own bypass, which keeps its timing and tails; process() is
    // called as before. Returns false when it has none: the caller then leaves out process() and delays the dry signal.
    virtual bool setBypassed(bool /*bypassed*/) noexcept { return false; }
};

class PluginHost {
public:
    // cacheDir keeps the catalog between runs. scannerProgram: executable that understands
    // `--scan-plugin <format> <file>`; normally the app itself.
    PluginHost(juce::File cacheDir, juce::File scannerProgram);
    ~PluginHost();

    // ---- Catalog (message thread)
    std::vector<PluginInfo> plugins() const;                                 // sorted by name
    const PluginInfo* find(const std::string& identifier) const;             // valid until the catalog changes
    // Finds the installed plug-in that best matches a reference saved on another machine.
    const PluginInfo* resolve(const PluginRef& ref) const;
    void setFavourite(const std::string& identifier, bool on);
    std::vector<juce::File> searchFolders(const std::string& format) const;  // defaults plus user folders
    void addSearchFolder(const juce::File& folder);
    void removeSearchFolder(const juce::File& folder);

    struct ScanStatus { bool running = false; int done = 0, total = 0; std::string current; std::vector<std::string> failed; };
    struct ScanOptions {
        int timeoutMs = 60000;                       // per plug-in; then it is stopped and counts as failed
        int parallel = 0;                            // plug-ins loaded at the same time, 0 = by number of cores
        bool defaultFolders = true;                  // false: only folders added with addSearchFolder()
        std::vector<std::string> formats;            // "VST3", "AudioUnit"...; empty = all this build knows
    };
    void setScanOptions(ScanOptions options);        // for the next scan
    void scan(bool rescanEverything = false);        // background; only new or changed files unless rescanEverything
    void cancelScan();
    ScanStatus scanStatus() const;
    Signal<> catalogChanged;                         // also fires while a scan makes progress

    // ---- Instances (message thread). `done` gets the processor or an error; it may be called before create() returns.
    void create(const PluginRef& ref, double sampleRate, int maxFrames, std::function<void(Result<std::unique_ptr<PluginProcessor>>)> done);

    // Runs the scanner side when the command line asks for it. Returns true when handled: exit then.
    static bool runScannerCommand(const juce::StringArray& args);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace bitlody
