#include "app/Log.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>

namespace bitlody {

namespace {

constexpr juce::int64 kKept = 256 * 1024;       // bytes of older messages that stay in the file

#if ! JUCE_MAC                                  // macOS writes a better report itself, unless somebody interferes

#if JUCE_WINDOWS
using PathChar = wchar_t;                       // names of users are not limited to one code page
#else
using PathChar = char;
#endif

// Prepared in advance, because a program that crashes should do as little as possible.
constexpr std::size_t kLongestPath = 2048;
PathChar crashPath[kLongestPath] = {};

void prepareCrashNote(const juce::File& file) {
   #if JUCE_WINDOWS
    const PathChar* path = file.getFullPathName().toWideCharPointer();
   #else
    const PathChar* path = file.getFullPathName().toRawUTF8();
   #endif
    std::size_t length = 0;
    while (path[length] != 0) ++length;
    if (length < kLongestPath) std::copy(path, path + length + 1, crashPath);
}

// Runs inside of the program that has just crashed: no logger, no locks, and only one attempt.
void writeCrashNote(void*) {
    static bool tried = false;
    if (tried || crashPath[0] == 0) return;
    tried = true;
    const auto trace = juce::SystemStats::getStackBacktrace();
    std::FILE* file = nullptr;
   #if JUCE_WINDOWS
    if (_wfopen_s(&file, crashPath, L"ab") != 0) return;
   #else
    file = std::fopen(crashPath, "ab");
   #endif
    if (!file) return;
    std::fputs("---- Bitlody " BITLODY_VERSION " crashed here:\n", file);
    std::fputs(trace.toRawUTF8(), file);
    std::fputs("\n", file);
    std::fclose(file);
}

#endif

}  // namespace

Log::Log(const juce::File& settingsDir) {
    const auto folder = settingsDir.getChildFile("Logs");
    if (folder.createDirectory().failed()) return;
    file_ = std::make_unique<juce::FileLogger>(folder.getChildFile("Bitlody.log"),
                                               "Bitlody " BITLODY_VERSION " on " + juce::SystemStats::getOperatingSystemName() + ", " + juce::SystemStats::getCpuModel() + ", started " + juce::Time::getCurrentTime().toString(true, true), kKept);
    setCurrentLogger(this);
   #if ! JUCE_MAC
    prepareCrashNote(folder.getChildFile("Crash.txt"));
    juce::SystemStats::setApplicationCrashHandler(writeCrashNote);
   #endif
}

Log::~Log() {
    if (getCurrentLogger() == this) setCurrentLogger(nullptr);
}

void Log::logMessage(const juce::String& message) {
    file_->logMessage(juce::Time::getCurrentTime().formatted("%H:%M:%S  ") + message);
    outputDebugString(message);
}

}  // namespace bitlody
