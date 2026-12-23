#pragma once
// A complete engine with the test devices. Without an audio device time only passes in run(), so everything
// happens on exact samples.
#include "engine/Engine.h"
#include "GraphRig.h"
#include "TestDevices.h"

#include <catch_amalgamated.hpp>
#include <juce_events/juce_events.h>

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::testing {

// A folder that disappears with the object.
class TempFolder {
public:
    TempFolder() : folder_(juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("bitlody-test-" + juce::Uuid().toDashedString())) { folder_.createDirectory(); }
    ~TempFolder() { folder_.deleteRecursively(); }
    TempFolder(const TempFolder&) = delete;
    TempFolder& operator=(const TempFolder&) = delete;
    const juce::File& file() const { return folder_; }
    juce::File operator/(const juce::String& path) const { return folder_.getChildFile(path); }

private:
    juce::File folder_;
};

// Lets the message loop run until something is the case. Returns whether it was, in the time given.
inline bool waitFor(const std::function<bool()>& condition, double seconds = 5.0) {
    const double end = juce::Time::getMillisecondCounterHiRes() + 1000.0 * seconds;
    while (!condition()) {
        if (juce::Time::getMillisecondCounterHiRes() > end) return false;
        juce::MessageManager::getInstance()->runDispatchLoopUntil(5);
    }
    return true;
}

inline Project emptySong(double bpm = 120.0) {
    Project p = Project::createEmpty();
    p.tempo = {{0, bpm, false}};
    return p;
}

class EngineRig {
public:
    explicit EngineRig(Project p = emptySong(), Engine::Options options = {}) : document(std::move(p)), engine(document, withDevices(std::move(options))) {
        problemConnection_ = engine.problem.connect([this](const std::string& text) { problems.push_back(text); });
    }

    // Continues for `frames` frames and returns what is heard.
    Stereo run(int frames) {
        Stereo out;
        out.l.resize(static_cast<std::size_t>(frames));
        out.r.resize(out.l.size());
        engine.pump(frames, out.l.data(), out.r.data());
        return out;
    }
    void edit(const std::function<void(Project&)>& fn, const std::string& mergeKey = {}) {
        REQUIRE(document.edit({"Test", Actor::user(), mergeKey}, [&](Project& p) -> Result<void> {
            fn(p);
            return {};
        }));
    }
    void session(const std::function<void(Project&)>& fn) {
        REQUIRE(document.edit({"Session", Actor::user(), {}, false}, [&](Project& p) -> Result<void> {
            fn(p);
            return {};
        }));
    }
    double beat() const { return engine.transport().tick / static_cast<double>(kTicksPerBeat); }

    Document document;
    Engine engine;
    std::vector<std::string> problems;

private:
    static Engine::Options withDevices(Engine::Options options) {
        options.openAudioDevice = false;
        if (options.devices == nullptr) options.devices = &testDevices();
        return options;
    }
    Connection problemConnection_;
};

}  // namespace bitlody::testing
