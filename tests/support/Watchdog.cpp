// Part of every test program: when a test case runs for minutes, or the program does not end, it says which one and where
// its threads are, and ends the program. On a build server nobody can look, and a test that hangs would only be known as "Timeout".
#include <catch_amalgamated.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>

#ifdef _WIN32
#include <windows.h>
// After windows.h
#include <dbghelp.h>
#include <tlhelp32.h>
#else
#include <execinfo.h>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#endif

namespace {

constexpr std::chrono::seconds kLongest = std::chrono::minutes(4);

#ifdef _WIN32

void printStack(HANDLE process, HANDLE thread, DWORD id) {
    CONTEXT context{};
    context.ContextFlags = CONTEXT_FULL;
    if (!GetThreadContext(thread, &context)) return;
    STACKFRAME64 frame{};
    frame.AddrPC.Mode = frame.AddrFrame.Mode = frame.AddrStack.Mode = AddrModeFlat;
#ifdef _M_ARM64
    const DWORD machine = IMAGE_FILE_MACHINE_ARM64;
    frame.AddrPC.Offset = context.Pc;
    frame.AddrFrame.Offset = context.Fp;
    frame.AddrStack.Offset = context.Sp;
#else
    const DWORD machine = IMAGE_FILE_MACHINE_AMD64;
    frame.AddrPC.Offset = context.Rip;
    frame.AddrFrame.Offset = context.Rbp;
    frame.AddrStack.Offset = context.Rsp;
#endif
    std::fprintf(stderr, "stuck: thread %lu\n", id);
    for (int i = 0; i < 40 && StackWalk64(machine, process, thread, &frame, &context, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr) && frame.AddrPC.Offset != 0; ++i) {
        alignas(SYMBOL_INFO) char room[sizeof(SYMBOL_INFO) + 256] = {};
        auto* symbol = reinterpret_cast<SYMBOL_INFO*>(room);
        symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
        symbol->MaxNameLen = 255;
        DWORD64 offset = 0;
        if (SymFromAddr(process, frame.AddrPC.Offset, &offset, symbol)) std::fprintf(stderr, "stuck:   %.110s\n", symbol->Name);
    }
}

void printStacks() {
    const HANDLE process = GetCurrentProcess();
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    SymInitialize(process, nullptr, TRUE);
    const HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (all == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Thread32First(all, &entry); more; more = Thread32Next(all, &entry)) {
        if (entry.th32OwnerProcessID != GetCurrentProcessId() || entry.th32ThreadID == GetCurrentThreadId()) continue;
        const HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, entry.th32ThreadID);
        if (thread == nullptr) continue;
        SuspendThread(thread);
        printStack(process, thread, entry.th32ThreadID);
        ResumeThread(thread);           // or it might hold a lock that printing the next one needs
        CloseHandle(thread);
    }
    CloseHandle(all);
}

#else

const pthread_t mainThread = pthread_self();

void printOwnStack(int) {
    void* frames[60];
    backtrace_symbols_fd(frames, backtrace(frames, 60), STDERR_FILENO);
}

void printStacks() {
    ::signal(SIGUSR2, printOwnStack);
    pthread_kill(mainThread, SIGUSR2);
    std::this_thread::sleep_for(std::chrono::seconds(1));
}

#endif

// Lives until the process is gone, because a program can also hang while it ends.
struct Guard {
    std::mutex mutex;
    std::string name;
    std::chrono::steady_clock::time_point until;

    void expect(const std::string& what, std::chrono::seconds within) {
        const std::lock_guard<std::mutex> lock(mutex);
        name = what;
        until = std::chrono::steady_clock::now() + within;
    }
    [[noreturn]] void watch() {
        for (;;) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            const std::lock_guard<std::mutex> lock(mutex);
            if (name.empty() || std::chrono::steady_clock::now() < until) continue;
            std::fflush(stdout);
            std::fprintf(stderr, "\nstuck: \"%s\" takes minutes, given up: FAILED:\n", name.c_str());
            std::fflush(stderr);
            printStacks();
            std::fflush(stderr);
            std::_Exit(97);
        }
    }
};

Guard& guard() {
    static Guard* const g = [] {
        auto* made = new Guard;
        std::thread([made] { made->watch(); }).detach();
        return made;
    }();
    return *g;
}

class Watchdog final : public Catch::EventListenerBase {
public:
    using EventListenerBase::EventListenerBase;
    void testCaseStarting(const Catch::TestCaseInfo& info) override { guard().expect(info.name, kLongest); }
    void testCaseEnded(const Catch::TestCaseStats&) override { guard().expect({}, kLongest); }
    void testRunEnded(const Catch::TestRunStats&) override { guard().expect("the end of the program", std::chrono::minutes(1)); }
};

}  // namespace

CATCH_REGISTER_LISTENER(Watchdog)