#include "api/commands/support/Samples.h"

#include "api/commands/support/Paths.h"
#include "host/Folders.h"

#include <algorithm>
#include <cstddef>

namespace bitlody::cmd {

std::vector<juce::File> sampleFolders(Session& session) {
    std::vector<juce::File> out;
    for (const auto& path : session.settings().get<std::vector<std::string>>(kFoldersSetting, {}))
        if (juce::File::isAbsolutePath(toJuce(path))) out.emplace_back(toJuce(path));
    return out;
}

std::vector<SampleFile> SampleIndex::files(const std::vector<juce::File>& folders, bool refresh) {
    static constexpr double kFreshSeconds = 60.0;
    static constexpr std::size_t kMostFiles = 200'000;
    const std::lock_guard lock(mutex_);
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    if (!refresh && folders == folders_ && !files_.empty() && now - read_ < kFreshSeconds) return files_;
    files_.clear();
    for (const auto& folder : folders)
        host::forEachFile(folder, MediaPool::supportedPatterns() + ";*.nki;*.sf2;*.vstpreset", [&](const juce::File& file) {
            files_.push_back({file, fromJuce(file.getRelativePathFrom(folder).replaceCharacter('\\', '/'))});
            return files_.size() < kMostFiles;
        });
    std::sort(files_.begin(), files_.end(), [](const SampleFile& a, const SampleFile& b) { return a.path < b.path; });
    folders_ = folders;
    read_ = juce::Time::getMillisecondCounterHiRes() * 0.001;
    return files_;
}

}  // namespace bitlody::cmd
