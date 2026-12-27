#pragma once
// The user's sample folders. They are listed in the settings under "library.folders" and searched for audio
// and instrument files by name. Reading large folders takes seconds, so the list is kept for a while.
#include "api/Session.h"

#include <juce_core/juce_core.h>

#include <mutex>
#include <string>
#include <vector>

namespace bitlody::cmd {

inline constexpr const char* kFoldersSetting = "library.folders";
std::vector<juce::File> sampleFolders(Session& session);

struct SampleFile {
    juce::File file;
    std::string path;           // below its folder, with forward slashes: "Drums/Kick 1.wav"
};

class SampleIndex {
public:
    // The files in these folders. Reads the disk when the folders are others than last time or a minute has
    // passed. For background threads.
    std::vector<SampleFile> files(const std::vector<juce::File>& folders, bool refresh = false);

private:
    std::mutex mutex_;
    std::vector<juce::File> folders_;
    std::vector<SampleFile> files_;
    double read_ = 0.0;         // when, in seconds of juce::Time::getMillisecondCounterHiRes()
};

}  // namespace bitlody::cmd
