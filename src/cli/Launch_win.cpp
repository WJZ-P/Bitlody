#include <juce_core/juce_core.h>

#if JUCE_WINDOWS

#include "cli/Launch.h"

#include <windows.h>

namespace bitlody::cli {

namespace {

// The way CommandLineToArgvW reads it back: backslashes count double in front of a quotation mark.
juce::String quoted(const std::string& argument) {
    const juce::String text = juce::String::fromUTF8(argument.c_str());
    if (text.isNotEmpty() && !text.containsAnyOf(" \t\"")) return text;
    juce::String out = "\"";
    int backslashes = 0;
    for (auto c = text.getCharPointer(); !c.isEmpty(); ++c) {
        if (*c == '\\') {
            ++backslashes;
            continue;
        }
        out << juce::String::repeatedString("\\", *c == '"' ? backslashes * 2 + 1 : backslashes) << juce::String::charToString(*c);
        backslashes = 0;
    }
    return out + juce::String::repeatedString("\\", backslashes * 2) + "\"";
}

}  // namespace

bool startDetached(const std::string& program, const std::vector<std::string>& arguments) {
    juce::String line = quoted(program);
    for (const auto& a : arguments) line << " " << quoted(a);
    const juce::String folder = juce::File(juce::String::fromUTF8(program.c_str())).getParentDirectory().getFullPathName();

    // Nothing is inherited: the AI client waits until everybody has closed the pipes it gave us. Some
    // clients put their programs into a job that ends with them; not all jobs let a program leave.
    for (const DWORD leaveJob : {static_cast<DWORD>(CREATE_BREAKAWAY_FROM_JOB), static_cast<DWORD>(0)}) {
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        std::vector<wchar_t> text(static_cast<std::size_t>(line.length()) * 2 + 1, L'\0');      // CreateProcessW may write into it
        line.copyToUTF16(text.data(), text.size() * sizeof(wchar_t));
        if (!CreateProcessW(nullptr, text.data(), nullptr, nullptr, FALSE, DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP | leaveJob, nullptr, folder.toWideCharPointer(), &startup, &process)) continue;
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        return true;
    }
    return false;
}

}  // namespace bitlody::cli

#endif
