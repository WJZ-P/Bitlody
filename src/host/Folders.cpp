#include "host/Folders.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace bitlody::host {

namespace {

constexpr int kDeepest = 24;

bool walk(const juce::File& folder, const juce::StringArray& patterns, int depth, const std::function<bool(const juce::File&)>& visit) {
    std::vector<juce::File> inside;
    for (const auto& entry : juce::RangedDirectoryIterator(folder, false, "*", juce::File::findFilesAndDirectories)) {
        if (entry.isHidden()) continue;
        auto file = entry.getFile();
        if (entry.isDirectory()) {
            if (depth < kDeepest && !leadsInCircles(file)) inside.push_back(std::move(file));
        } else if (std::any_of(patterns.begin(), patterns.end(), [&](const auto& p) { return file.getFileName().matchesWildcard(p, true); })) {
            if (!visit(file)) return false;
        }
    }
    for (const auto& f : inside)
        if (!walk(f, patterns, depth + 1, visit)) return false;
    return true;
}

}  // namespace

// By identity, not by path: on Windows one folder has several (C:\Users\RUNNER~1, a letter for a network drive), and
// folders that OneDrive keeps count as links there although they lead nowhere else.
bool leadsInCircles(const juce::File& folder) {
    if (!folder.isSymbolicLink()) return false;
    const auto target = folder.getFileIdentifier();
    if (target == 0) return true;               // leads nowhere, or may not be read
    for (auto around = folder.getParentDirectory(); ; around = around.getParentDirectory()) {
        if (around.getFileIdentifier() == target) return true;
        if (around == around.getParentDirectory()) return false;
    }
}

void forEachFile(const juce::File& folder, const juce::String& patterns, const std::function<bool(const juce::File&)>& visit) {
    if (folder.isDirectory()) walk(folder, juce::StringArray::fromTokens(patterns, ";", {}), 0, visit);
}

}  // namespace bitlody::host
