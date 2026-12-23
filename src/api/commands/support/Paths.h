#pragma once
// File paths in commands. Callers write them in the way of their system, with either slash; answers always
// use forward slashes, which every system understands and which need no escaping in JSON.
#include "core/Result.h"

#include <juce_core/juce_core.h>

#include <string>

namespace bitlody::cmd {

inline juce::String toJuce(const std::string& s) { return juce::String::fromUTF8(s.data(), static_cast<int>(s.size())); }
inline std::string fromJuce(const juce::String& s) { return s.toStdString(); }

std::string pathText(const juce::File& file);

// An absolute path, or one relative to `base` when that is a folder. Accepts "C:/a/b.wav", "C:\\a\\b.wav",
// "~/a.wav", "file:///..." and quotes around it. The file does not have to exist.
Result<juce::File> readPath(const std::string& text, const std::string& name, const juce::File& base = {});
// The same for a file that must be there. Suggests files with similar names from the same folder.
Result<juce::File> readExistingFile(const std::string& text, const std::string& name, const juce::File& base = {});

// "mix.wav" -> "mix 2.wav" when the file exists.
juce::File unusedFile(const juce::File& wanted);

}  // namespace bitlody::cmd
