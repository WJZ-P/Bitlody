#pragma once
// Conversions between std::string (UTF-8) and juce::String inside the host module.
#include <juce_core/juce_core.h>

#include <cstring>
#include <exception>
#include <string>

namespace bitlody::host {

inline juce::String toJuce(const std::string& s) { return juce::String::fromUTF8(s.data(), static_cast<int>(s.size())); }
inline std::string fromJuce(const juce::String& s) { return s.toStdString(); }

// What an exception says, in whatever encoding its author has written it.
inline std::string messageOf(const std::exception& e) { return fromJuce(juce::String::createStringFromData(e.what(), static_cast<int>(std::strlen(e.what())))); }

}  // namespace bitlody::host
