#include "api/commands/support/Paths.h"

#include "api/commands/support/Find.h"
#include "api/commands/support/Reading.h"

#include <algorithm>
#include <vector>

namespace bitlody::cmd {

std::string pathText(const juce::File& file) {
    std::string s = fromJuce(file.getFullPathName());
#if JUCE_WINDOWS
    std::replace(s.begin(), s.end(), '\\', '/');
#endif
    return s;
}

Result<juce::File> readPath(const std::string& text, const std::string& name, const juce::File& base) {
    juce::String path = toJuce(text).trim().unquoted();
    if (path.isEmpty()) return makeError("invalid_params", name + ": the path is empty.");
    if (path.startsWithIgnoreCase("file:")) return juce::URL(path).getLocalFile();
    const bool windowsPath = path.length() > 2 && juce::CharacterFunctions::isLetter(path[0]) && path[1] == ':' && (path[2] == '/' || path[2] == '\\');
#if JUCE_WINDOWS
    path = path.replaceCharacter('/', '\\');
#else
    if (windowsPath) return makeError("invalid_params", name + ": \"" + text + "\" is a Windows path, but this computer does not run Windows.", "Give a path on this computer, e.g. \"" + pathText(juce::File::getSpecialLocation(juce::File::userMusicDirectory)) + "/kick.wav\".");
#endif
    if (windowsPath || juce::File::isAbsolutePath(path)) return juce::File(path);
    if (base == juce::File()) return makeError("invalid_params", name + ": \"" + text + "\" is not a full path.", "Give the whole path, e.g. \"" + pathText(juce::File::getSpecialLocation(juce::File::userMusicDirectory)) + "/kick.wav\".");
    return base.getChildFile(path);
}

Result<juce::File> readExistingFile(const std::string& text, const std::string& name, const juce::File& base) {
    auto file = readPath(text, name, base);
    if (!file || file->existsAsFile()) return file;
    if (file->isDirectory()) return makeError("invalid_params", name + ": " + pathText(*file) + " is a folder, not a file.");
    const auto folder = file->getParentDirectory();
    if (!folder.isDirectory()) return makeError("not_found", name + ": there is no folder " + pathText(folder) + ".");
    std::vector<std::string> names;
    for (const auto& f : folder.findChildFiles(juce::File::findFiles, false)) {
        names.push_back(fromJuce(f.getFileName()));
        if (names.size() == 2000) break;
    }
    const auto nearby = closest(fromJuce(file->getFileName()), names);
    return makeError("not_found", name + ": there is no file " + pathText(*file) + ".", nearby.empty() ? "" : "In the same folder: " + joined(nearby) + ".");
}

juce::File unusedFile(const juce::File& wanted) {
    if (!wanted.exists()) return wanted;
    const auto folder = wanted.getParentDirectory();
    const auto stem = wanted.getFileNameWithoutExtension(), extension = wanted.getFileExtension();
    for (int n = 2;; ++n)
        if (const auto file = folder.getChildFile(stem + " " + juce::String(n) + extension); !file.exists()) return file;
}

}  // namespace bitlody::cmd
