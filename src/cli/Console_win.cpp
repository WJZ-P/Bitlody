// The parts of Console.h that are different on Windows: programs get their arguments in an old character
// set, consoles expect one, and the standard streams change line ends unless they are told not to.
#include <juce_core/juce_core.h>

#if JUCE_WINDOWS

#include "cli/Console.h"

#include <windows.h>
#include <shellapi.h>

#include <fcntl.h>
#include <io.h>

#include <cstdio>
#include <cstdlib>
#include <iostream>

namespace bitlody::cli {

namespace {

UINT outputBefore = 0, inputBefore = 0;

// The console belongs to the shell, which goes on using it.
void restoreConsole() {
    if (outputBefore != 0) SetConsoleOutputCP(outputBefore);
    if (inputBefore != 0) SetConsoleCP(inputBefore);
}

}  // namespace

void prepareConsole() {
    outputBefore = GetConsoleOutputCP();
    inputBefore = GetConsoleCP();
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    std::atexit(restoreConsole);
    for (std::FILE* stream : {stdin, stdout, stderr}) _setmode(_fileno(stream), _O_BINARY);
    std::ios::sync_with_stdio(false);
}

std::vector<std::string> argumentsOf(int argc, char** argv) {
    std::vector<std::string> out;
    int count = 0;
    if (LPWSTR* all = CommandLineToArgvW(GetCommandLineW(), &count)) {
        for (int i = 1; i < count; ++i) out.push_back(juce::String(all[i]).toStdString());
        LocalFree(all);
    } else {
        for (int i = 1; i < argc; ++i) out.emplace_back(argv[i]);
    }
    return out;
}

bool errorsAreRead() { return _isatty(_fileno(stderr)) != 0; }

}  // namespace bitlody::cli

#endif
