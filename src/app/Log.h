#pragma once
// The log file, <settings>/Logs/Bitlody.log, and a note about the place where the program crashed.
#include <juce_core/juce_core.h>

#include <memory>

namespace bitlody {

// While it lives, juce::Logger::writeToLog() writes to the file (and to the debugger or the terminal).
class Log final : private juce::Logger {
public:
    explicit Log(const juce::File& settingsDir);
    ~Log() override;

private:
    void logMessage(const juce::String& message) override;
    std::unique_ptr<juce::FileLogger> file_;
};

}  // namespace bitlody
