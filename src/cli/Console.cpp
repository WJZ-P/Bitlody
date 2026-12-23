#include "cli/Console.h"

#include <juce_core/juce_core.h>

#include <atomic>
#include <csignal>
#include <cstdio>
#include <iostream>
#include <iterator>
#include <mutex>

#if !JUCE_WINDOWS
 #include <unistd.h>
#endif

namespace bitlody::cli {

namespace {

std::mutex mutex;                       // one text at a time
std::atomic<bool> outputOpen{true};
std::size_t progressWidth = 0;          // what has to be wiped away before the next text
bool inChinese = false;

void hideProgress() {
    if (progressWidth == 0) return;
    std::fputs(("\r" + std::string(progressWidth, ' ') + "\r").c_str(), stderr);
    progressWidth = 0;
}

void write(std::FILE* to, const std::string& text) {
    const std::lock_guard<std::mutex> lock(mutex);
    hideProgress();
    const std::string line = text + "\n";
    const bool written = std::fwrite(line.data(), 1, line.size(), to) == line.size() && std::fflush(to) == 0;
    if (!written && to == stdout) outputOpen = false;
}

}  // namespace

#if !JUCE_WINDOWS
void prepareConsole() {
    std::signal(SIGPIPE, SIG_IGN);      // when somebody hangs up, only that write fails, not the whole program
    std::ios::sync_with_stdio(false);
}

std::vector<std::string> argumentsOf(int argc, char** argv) { return argc > 1 ? std::vector<std::string>(argv + 1, argv + argc) : std::vector<std::string>(); }

static bool errorsAreRead() { return isatty(STDERR_FILENO) != 0; }
#else
bool errorsAreRead();                   // Console_win.cpp
#endif

void print(const std::string& text) { write(stdout, text); }
void complain(const std::string& text) { write(stderr, text); }

void showProgress(const std::string& text) {
    static const bool visible = errorsAreRead();
    if (!visible) return;
    const std::lock_guard<std::mutex> lock(mutex);
    hideProgress();
    std::fputs(text.c_str(), stderr);
    std::fflush(stderr);
    progressWidth = text.size();        // Chinese characters need three bytes and two columns, so this is enough
}

bool outputIsOpen() { return outputOpen; }

bool readLine(std::string& line) {
    if (!std::getline(std::cin, line)) return false;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    return true;
}

std::string readAll() { return std::string(std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>()); }

void speakChinese(bool chinese) { inChinese = chinese; }
std::string tr(const char* english, const char* chinese) { return inChinese ? chinese : english; }

}  // namespace bitlody::cli
