#pragma once
// Crash recovery uses small song snapshots that share the working media folder.
// Each running window owns one lock and a bounded set of recovery points.
#include "api/Session.h"

#include <cstdint>
#include <string>
#include <vector>

namespace bitlody::recovery {

constexpr int kGenerations = 5;
juce::String lockName(const juce::String& window);
void markActive(const juce::String& window, bool active);
bool references(const juce::File& settings, const juce::File& media);
std::vector<juce::File> points(const juce::File& settings);
bool write(const juce::File& settings, const juce::String& window, std::uint64_t revision,
           const Project& project, const juce::File& song, const juce::File& media);
void clear(const juce::File& settings, const juce::String& window);
// Staged outside the live song. Cancellation or a failed import only deletes our private copy.
struct Prepared {
    juce::File work;
    Result<Project> song = makeError("read_failed", "Could not read the recovery point.");
    ~Prepared();
    Result<void> publish(Session& session);
};
Result<Project> prepare(const juce::File& settings, const std::string& id, bool bypassPlugins, const juce::File& work);

}  // namespace bitlody::recovery
