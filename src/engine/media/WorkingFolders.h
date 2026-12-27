#pragma once
// Working audio can outlive the app after a crash. The recovery list gets the last say
// even if a folder's timestamp predates the retention window.
#include <juce_core/juce_core.h>

#include <algorithm>
#include <functional>

namespace bitlody::engine {

inline constexpr const char* kUnsavedPrefix = "Song-";
inline constexpr const char* kLastUse = ".bitlody-active";

inline void sweepWorkingFolders(const juce::File& root, const juce::File& keep, juce::Time now,
                                const std::function<bool(const juce::File&)>& neededForRecovery) {
    const auto oldest = now - juce::RelativeTime::days(14);
    for (const auto& other : root.findChildFiles(juce::File::findDirectories, false, juce::String(kUnsavedPrefix) + "*")) {
        if (other == keep || other.isSymbolicLink()) continue;
        const auto used = std::max(other.getLastModificationTime(), other.getChildFile(kLastUse).getLastModificationTime());
        if (used >= oldest || (neededForRecovery && neededForRecovery(other))) continue;
        other.deleteRecursively();
    }
}

}  // namespace bitlody::engine
