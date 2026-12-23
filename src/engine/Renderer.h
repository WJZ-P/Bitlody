#pragma once
// Renders songs into memory in the background, one after the other. Every render has devices of its own:
// it does not disturb playback, and the same song gives the same result each time. Plug-ins are created and
// destroyed on the message thread, the work is done on others.
#include "engine/DeviceRack.h"
#include "engine/Engine.h"

#include <juce_events/juce_events.h>

#include <deque>
#include <functional>
#include <memory>

namespace bitlody::engine {

class Renderer final : private juce::AsyncUpdater {
public:
    struct Setup {
        const std::vector<DeviceSpec>* specs = nullptr;
        std::function<void(const PluginRef&, double sampleRate, int maxFrames, DeviceRack::PluginDone)> createPlugin;
        std::function<AudioDataPtr(const Media&)> loadMedia;                // any thread
        std::function<AudioDataPtr(const std::string& path)> loadFile;
    };
    using Done = std::function<void(Result<RenderResult>)>;

    explicit Renderer(Setup setup);
    ~Renderer() override;                               // cancels everything; nobody is told

    // ---- Message thread
    // The project must be set. `done` is called later, never from inside this function.
    std::shared_ptr<RenderJob> start(RenderRequest request, bool chaseNotes, Done done);
    // Takes the next step: starts what is waiting, delivers what is finished. The message loop does it as well.
    void poll();
    bool busy() const noexcept { return !tasks_.empty(); }

private:
    struct Task;
    class Worker;
    void prepare(Task& task);
    Result<RenderResult> render(Task& task) const;
    void handleAsyncUpdate() override { poll(); }
    void later();

    const Setup setup_;
    std::deque<std::unique_ptr<Task>> tasks_;           // the first one is being worked on
    bool polling_ = false;
};

}  // namespace bitlody::engine
