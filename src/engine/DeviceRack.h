#pragma once
// The running devices of a song. Creates them, keeps their settings in step with the model, loads samples
// in the background, and keeps removed devices for a while, so that undo brings a plug-in back at once.
//
// Used twice: by the live engine, and by the renderer with devices of its own. All functions are called by
// one thread at a time, which has to be the message thread for everything that touches a plug-in.
#include "core/Model.h"
#include "devices/Device.h"
#include "engine/Background.h"
#include "engine/Engine.h"
#include "engine/graph/DeviceSlot.h"
#include "host/PluginHost.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::engine {

class DeviceRack {
public:
    using PluginDone = std::function<void(Result<std::unique_ptr<PluginProcessor>>)>;
    struct Setup {
        const std::vector<DeviceSpec>* specs = nullptr;                 // the built-in devices
        std::function<void(const PluginRef&, double sampleRate, int maxFrames, PluginDone)> createPlugin;     // see PluginHost::create()
        std::function<AudioDataPtr(const Media&)> loadMedia;            // any thread
        std::function<AudioDataPtr(const std::string& path)> loadFile;
        int threads = 2;                                                // for loading
        bool offline = false;                                           // for rendering to a file
    };
    explicit DeviceRack(Setup setup);
    ~DeviceRack();

    // Something is ready for poll(). Any thread. Set before the first use.
    std::function<void()> news;
    // The user turned a knob in the window of a plug-in; index -1: something that is not a parameter.
    std::function<void(DeviceId, int index)> edited;

    // Sample rate and longest block for plug-ins. No audio may run through the devices during the call.
    void prepare(double sampleRate, int maxFrames);
    // Adapts the devices to a new state of the song. wanted: leave the others out.
    void follow(ProjectPtr project, const std::function<bool(const Track&, const Device&)>& wanted = {});
    // Tries plug-ins again that could not be found, if they are available now.
    void retryMissing(const std::function<bool(const PluginRef&)>& available);
    void clear();                                                       // another song

    // Picks up what was loaded and looks for changes. Returns the devices whose status, parameter list or
    // latency is different now: the plan has to be built again.
    std::vector<DeviceId> poll();
    // Waits for the samples of built-in devices. Plug-ins arrive through the message loop.
    void wait() { background_->wait(); }
    bool loadingPlugins() const;

    std::shared_ptr<DeviceSlot> playable(DeviceId device) const;        // null while loading and when missing
    std::shared_ptr<DeviceSlot> slot(DeviceId device) const;            // also while its samples are being loaded
    DeviceStatus status(DeviceId device) const;
    const DeviceSpec* spec(const std::string& type) const noexcept;
    std::vector<std::pair<DeviceId, PluginProcessor*>> plugins() const; // those that are running

    // ---- What happened inside a plug-in and is about to be written into the song.
    // The value of a parameter that was turned in the plug-in's window. Empty when the song knows it already.
    std::optional<double> takeEdit(DeviceId device, int index);
    // The state of the plug-in, and a promise: when the song contains it, it is not loaded into the plug-in
    // again. replaces: it is a new state for undo as well, not only a more recent picture of the same one.
    // Null when nothing is different from the song.
    std::unique_ptr<Cow<std::string>> takeState(DeviceId device, bool replaces);

private:
    using StatePtr = std::shared_ptr<const std::string>;

    // The state of a built-in device on its way into the device. The newest one wins.
    struct Loading {
        std::mutex mutex;
        ProjectPtr project;                     // where the state and its media are; null: nothing to do
        Cow<Json> state;
        bool running = false, finished = false;
        std::string message;                    // the first complaint of the device
        std::set<MediaId> used;
    };
    struct Entry {
        Cow<Device> model;                      // as it was applied last
        std::shared_ptr<DeviceSlot> slot;
        DeviceStatus status;
        std::shared_ptr<Loading> loading = std::make_shared<Loading>();
        std::set<MediaId> used;                 // files that the state refers to
        int latency = 0;                        // reported last
        std::uint64_t pass = 0;                 // last seen in this follow()
        double removedAt = 0.0;
        // ---- Plug-ins only
        std::uint64_t ticket = 0;               // of the request under way
        double restoredAt = 0.0;                // when it was given a state as a whole
        std::string initialState;               // what an empty Device::pluginState stands for
        std::vector<StatePtr> states;           // all of these describe what the plug-in is like now
        std::vector<float> values;              // parameters as they are without automation
        std::map<int, float> base;              // the same without Device::params, for those that are in there
        std::vector<Connection> connections;
    };

    void update(const Cow<Device>& model, const std::set<MediaId>& changedFiles);
    void create(Entry& e, const Cow<Device>& model);
    void updatePlugin(Entry& e, const Device& before);
    void restore(Entry& e);
    void applyOverrides(Entry& e);
    void anchorAutomated(const Track& track);
    void arrive(DeviceId device, std::uint64_t ticket, Result<std::unique_ptr<PluginProcessor>> result);
    void load(Entry& e);
    void settle(DeviceSlot& slot);
    void note(DeviceId device);

    const Setup setup_;
    double sampleRate_ = 48000.0;
    int maxFrames_ = 256;
    ProjectPtr project_;
    std::map<DeviceId, Entry> entries_, removed_;
    std::vector<DeviceId> changed_;
    std::uint64_t pass_ = 0, tickets_ = 0;
    std::unique_ptr<EventBuffer> noEvents_ = std::make_unique<EventBuffer>();
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::unique_ptr<Background> background_;    // the last member: its threads use the others
};

}  // namespace bitlody::engine
