#include <juce_core/juce_core.h>

#if JUCE_WINDOWS

#include "assistant/ChildProgram.h"

#ifndef NOMINMAX
 #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cwchar>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::assistant {

namespace {

juce::String fromUtf8(const std::string& s) { return juce::String::fromUTF8(s.data(), static_cast<int>(s.size())); }

class Handle {
public:
    Handle() = default;
    explicit Handle(HANDLE h) : h_(h) {}
    ~Handle() { close(); }
    Handle(Handle&& o) noexcept : h_(std::exchange(o.h_, nullptr)) {}
    Handle& operator=(Handle&& o) noexcept {
        if (this != &o) {
            close();
            h_ = std::exchange(o.h_, nullptr);
        }
        return *this;
    }
    void close() {
        if (h_ != nullptr && h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
        h_ = nullptr;
    }
    HANDLE get() const noexcept { return h_; }
    bool good() const noexcept { return h_ != nullptr && h_ != INVALID_HANDLE_VALUE; }

private:
    HANDLE h_ = nullptr;
};

// The way CommandLineToArgvW reads it back: backslashes count double in front of a quotation mark.
juce::String quotedArgument(const std::string& argument) {
    const juce::String text = fromUtf8(argument);
    if (text.isNotEmpty() && !text.containsAnyOf(" \t\"&|<>^()%!")) return text;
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

// "NAME=value" one after the other, sorted by nobody, with an empty one at the end.
std::vector<wchar_t> environmentWith(const std::vector<std::pair<std::string, std::string>>& changes) {
    std::vector<wchar_t> out;
    const auto add = [&out](const std::wstring& entry) {
        out.insert(out.end(), entry.begin(), entry.end());
        out.push_back(L'\0');
    };
    if (LPWCH all = GetEnvironmentStringsW()) {
        for (const wchar_t* entry = all; *entry != L'\0'; entry += std::wcslen(entry) + 1) {
            const std::wstring text = entry;
            const std::wstring name = text.substr(0, text.find(L'=', 1));       // "=C:=C:\\folder" exists too
            bool changed = false;
            for (const auto& c : changes) changed |= fromUtf8(c.first).equalsIgnoreCase(juce::String(name.c_str()));
            if (!changed) add(text);
        }
        FreeEnvironmentStringsW(all);
    }
    for (const auto& [name, value] : changes)
        if (!value.empty()) add(std::wstring(fromUtf8(name + "=" + value).toWideCharPointer()));
    if (out.empty()) out.push_back(L'\0');
    out.push_back(L'\0');
    return out;
}

std::string lastProblem() {
    const DWORD code = GetLastError();
    wchar_t text[512] = {};
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0, text, 511, nullptr);
    const juce::String message = juce::String(text).trim();
    return (message.isEmpty() ? "Windows error " + juce::String(static_cast<juce::int64>(code)) : message).toStdString();
}

class WindowsProgram final : public RunningProgram {
public:
    WindowsProgram(Handle process, Handle job, Handle output) : process_(std::move(process)), job_(std::move(job)), output_(std::move(output)) {}
    ~WindowsProgram() override { TerminateJobObject(job_.get(), 1); }
    int read(char* buffer, int size) override {
        DWORD n = 0;
        return ReadFile(output_.get(), buffer, static_cast<DWORD>(size), &n, nullptr) ? static_cast<int>(n) : 0;
    }
    int wait() override {
        WaitForSingleObject(process_.get(), INFINITE);
        DWORD code = 0;
        GetExitCodeProcess(process_.get(), &code);
        return static_cast<int>(code);
    }
    void end(bool) override { TerminateJobObject(job_.get(), 1); }

private:
    Handle process_, job_, output_;
};

}  // namespace

std::unique_ptr<RunningProgram> RunningProgram::start(const ProgramStart& s, const std::string& errors, std::string& problem) {
    SECURITY_ATTRIBUTES shared = {sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE readEnd = nullptr, writeEnd = nullptr;
    if (!CreatePipe(&readEnd, &writeEnd, &shared, 0)) {
        problem = lastProblem();
        return nullptr;
    }
    Handle output(readEnd), childOutput(writeEnd);
    SetHandleInformation(output.get(), HANDLE_FLAG_INHERIT, 0);
    const juce::String inputName = s.input.empty() ? juce::String("NUL") : fromUtf8(s.input), errorName = fromUtf8(errors);
    Handle childInput(CreateFileW(inputName.toWideCharPointer(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &shared, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    Handle childErrors(CreateFileW(errorName.toWideCharPointer(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &shared, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!childInput.good() || !childErrors.good()) {
        problem = lastProblem();
        return nullptr;
    }

    juce::String line = quotedArgument(s.program);
    for (const auto& a : s.arguments) line << " " << quotedArgument(a);
    // What npm installs are scripts, which only the command interpreter can run. It takes the outer quotation marks away.
    const juce::String lower = fromUtf8(s.program).toLowerCase();
    if (lower.endsWith(".cmd") || lower.endsWith(".bat")) line = "cmd.exe /d /s /c \"" + line + "\"";
    std::wstring lineText(line.toWideCharPointer());        // CreateProcessW may write into it
    std::vector<wchar_t> environment = environmentWith(s.environment);

    // Only these three handles go to the program; without the list it would get all that Bitlody has open.
    HANDLE inherited[] = {childInput.get(), childOutput.get(), childErrors.get()};
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<unsigned char> memory(size);
    auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory.data());
    if (!InitializeProcThreadAttributeList(attributes, 1, 0, &size) || !UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited, sizeof(inherited), nullptr, nullptr)) {
        problem = lastProblem();
        return nullptr;
    }
    STARTUPINFOEXW startup = {};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = childInput.get();
    startup.StartupInfo.hStdOutput = childOutput.get();
    startup.StartupInfo.hStdError = childErrors.get();
    startup.lpAttributeList = attributes;
    PROCESS_INFORMATION process = {};
    const juce::String folder = fromUtf8(s.folder);
    static constexpr DWORD kFlags = CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED;
    const BOOL started = CreateProcessW(nullptr, lineText.data(), nullptr, nullptr, TRUE, kFlags, environment.data(), folder.isEmpty() ? nullptr : folder.toWideCharPointer(), &startup.StartupInfo, &process);
    if (!started) problem = lastProblem();
    DeleteProcThreadAttributeList(attributes);
    if (!started) return nullptr;

    // The job ends everything in it when Bitlody closes or crashes. It is set up before the program does its first step.
    Handle job(CreateJobObjectW(nullptr, nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    AssignProcessToJobObject(job.get(), process.hProcess);
    ResumeThread(process.hThread);
    CloseHandle(process.hThread);
    return std::make_unique<WindowsProgram>(Handle(process.hProcess), std::move(job), std::move(output));
}

}  // namespace bitlody::assistant

#endif
