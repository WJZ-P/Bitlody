#include <juce_core/juce_core.h>

#if JUCE_WINDOWS

#include "Child.h"

#include <windows.h>

#include <mutex>
#include <thread>

namespace bitlody::test {

namespace {

std::wstring wide(const std::string& text) { return juce::String::fromUTF8(text.c_str()).toWideCharPointer(); }

// The way CommandLineToArgvW reads it back.
std::wstring quoted(const std::string& argument) {
    std::wstring out = L"\"";
    std::size_t backslashes = 0;
    for (const wchar_t c : wide(argument)) {
        if (c == L'\\') {
            ++backslashes;
            continue;
        }
        out.append(c == L'"' ? backslashes * 2 + 1 : backslashes, L'\\');
        backslashes = 0;
        out += c;
    }
    out.append(backslashes * 2, L'\\');
    return out + L"\"";
}

}  // namespace

struct Child::Impl {
    HANDLE process = nullptr, input = nullptr;
    mutable std::mutex mutex;
    std::string out, err;
    std::optional<int> code;
    std::vector<std::thread> threads;

    void readAll(HANDLE from, std::string& to) {
        char buffer[4096];
        for (DWORD n = 0; ReadFile(from, buffer, sizeof(buffer), &n, nullptr) && n > 0;) {
            const std::lock_guard<std::mutex> lock(mutex);
            to.append(buffer, n);
        }
        CloseHandle(from);
    }
};

Child::Child(const std::string& program, const std::vector<std::string>& arguments, const std::map<std::string, std::string>& environment) : impl_(std::make_unique<Impl>()) {
    SECURITY_ATTRIBUTES inherited{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE inRead = nullptr, inWrite = nullptr, outRead = nullptr, outWrite = nullptr, errRead = nullptr, errWrite = nullptr;
    if (!CreatePipe(&inRead, &inWrite, &inherited, 0) || !CreatePipe(&outRead, &outWrite, &inherited, 0) || !CreatePipe(&errRead, &errWrite, &inherited, 0)) return;
    for (HANDLE own : {inWrite, outRead, errRead}) SetHandleInformation(own, HANDLE_FLAG_INHERIT, 0);

    std::wstring line = quoted(program);
    for (const auto& a : arguments) line += L" " + quoted(a);
    std::wstring variables;
    if (LPWCH all = GetEnvironmentStringsW()) {
        for (const wchar_t* v = all; *v != 0; v += wcslen(v) + 1) {
            const std::string variable = juce::String(v).toStdString();
            if (environment.count(variable.substr(0, variable.find('=', 1))) == 0) variables.append(v).push_back(0);
        }
        FreeEnvironmentStringsW(all);
    }
    for (const auto& [name, value] : environment) variables.append(wide(name + "=" + value)).push_back(0);
    variables.push_back(0);

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = inRead;
    startup.hStdOutput = outWrite;
    startup.hStdError = errWrite;
    PROCESS_INFORMATION process{};
    if (CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, variables.data(), nullptr, &startup, &process)) {
        CloseHandle(process.hThread);
        impl_->process = process.hProcess;
    }
    for (HANDLE end : {inRead, outWrite, errWrite}) CloseHandle(end);
    impl_->input = inWrite;
    auto* self = impl_.get();
    self->threads.emplace_back([self, errRead] { self->readAll(errRead, self->err); });
    self->threads.emplace_back([self, outRead] {
        self->readAll(outRead, self->out);
        if (!self->process) return;
        WaitForSingleObject(self->process, INFINITE);
        DWORD code = 0;
        GetExitCodeProcess(self->process, &code);
        const std::lock_guard<std::mutex> lock(self->mutex);
        self->code = static_cast<int>(code);
    });
}

Child::~Child() {
    closeInput();
    kill();
    for (auto& t : impl_->threads) t.join();
    if (impl_->process) CloseHandle(impl_->process);
}

bool Child::started() const { return impl_->process != nullptr; }

bool Child::write(const std::string& text) {
    DWORD written = 0;
    return impl_->input && WriteFile(impl_->input, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) && written == text.size();
}

void Child::closeInput() {
    if (impl_->input) CloseHandle(impl_->input);
    impl_->input = nullptr;
}

std::string Child::output() const {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->out;
}
std::string Child::errors() const {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->err;
}
std::optional<int> Child::exitCode() const {
    const std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->code;
}
void Child::kill() {
    if (impl_->process && !exitCode()) TerminateProcess(impl_->process, 1);
}

}  // namespace bitlody::test

#endif
