#include <juce_core/juce_core.h>

#if !JUCE_WINDOWS

#include "assistant/ChildProgram.h"

#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <thread>

#if JUCE_MAC
 #include <crt_externs.h>
#else
extern char** environ;
#endif

namespace bitlody::assistant {

namespace {

std::vector<std::string> environmentWith(const std::vector<std::pair<std::string, std::string>>& changes) {
   #if JUCE_MAC
    char** all = *_NSGetEnviron();
   #else
    char** all = environ;
   #endif
    std::vector<std::string> out;
    for (; all != nullptr && *all != nullptr; ++all) {
        const std::string entry = *all;
        const std::string name = entry.substr(0, entry.find('='));
        bool changed = false;
        for (const auto& c : changes) changed |= c.first == name;
        if (!changed) out.push_back(entry);
    }
    for (const auto& [name, value] : changes)
        if (!value.empty()) out.push_back(name + "=" + value);
    return out;
}

std::vector<char*> pointers(std::vector<std::string>& texts) {
    std::vector<char*> out;
    for (auto& t : texts) out.push_back(t.data());
    out.push_back(nullptr);
    return out;
}

class PosixProgram final : public RunningProgram {
public:
    PosixProgram(pid_t pid, int output) : pid_(pid), output_(output) {}
    ~PosixProgram() override {
        ::close(output_);
        if (!reaped_) {
            ::kill(-pid_, SIGKILL);
            int status = 0;
            ::waitpid(pid_, &status, 0);
        }
    }
    int read(char* buffer, int size) override {
        for (;;) {
            const auto n = ::read(output_, buffer, static_cast<std::size_t>(size));
            if (n >= 0) return static_cast<int>(n);
            if (errno != EINTR) return 0;
        }
    }
    int wait() override {
        int status = 0;
        // After end() it gets two seconds to put its things in order.
        for (int patience = 100;;) {
            const pid_t done = ::waitpid(pid_, &status, WNOHANG);
            if (done == pid_ || (done < 0 && errno != EINTR)) break;
            if (ended_ && --patience < 0) ::kill(-pid_, SIGKILL);
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        reaped_ = true;
        return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
    }
    void end(bool atOnce) override {
        ended_ = true;
        if (!reaped_) ::kill(-pid_, atOnce ? SIGKILL : SIGTERM);
    }

private:
    const pid_t pid_;                       // also the number of its process group
    const int output_;
    std::atomic<bool> ended_{false}, reaped_{false};
};

}  // namespace

std::unique_ptr<RunningProgram> RunningProgram::start(const ProgramStart& s, const std::string& errors, std::string& problem) {
    int ends[2] = {-1, -1};
    if (::pipe(ends) != 0) {
        problem = std::strerror(errno);
        return nullptr;
    }
    for (const int end : ends) ::fcntl(end, F_SETFD, FD_CLOEXEC);

    std::vector<std::string> arguments = {s.program};
    if (!s.folder.empty()) arguments = {"/bin/sh", "-c", "cd \"$0\" && exec \"$@\"", s.folder, s.program};       // there is no portable way to say it in posix_spawn
    arguments.insert(arguments.end(), s.arguments.begin(), s.arguments.end());
    const std::string program = arguments.front();
    std::vector<std::string> environment = environmentWith(s.environment);
    const std::vector<char*> argv = pointers(arguments), envp = pointers(environment);

    posix_spawn_file_actions_t files;
    posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_addopen(&files, STDIN_FILENO, s.input.empty() ? "/dev/null" : s.input.c_str(), O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&files, ends[1], STDOUT_FILENO);
    posix_spawn_file_actions_addopen(&files, STDERR_FILENO, errors.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
    short flags = POSIX_SPAWN_SETPGROUP;    // a group of its own, so that it can be ended with all its children
   #ifdef POSIX_SPAWN_CLOEXEC_DEFAULT
    flags = static_cast<short>(flags | POSIX_SPAWN_CLOEXEC_DEFAULT);
   #endif
    posix_spawnattr_setpgroup(&attributes, 0);
    posix_spawnattr_setflags(&attributes, flags);
    pid_t pid = 0;
    const int failure = ::posix_spawn(&pid, program.c_str(), &files, &attributes, argv.data(), envp.data());
    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&files);
    ::close(ends[1]);
    if (failure != 0) {
        ::close(ends[0]);
        problem = std::strerror(failure);
        return nullptr;
    }
    return std::make_unique<PosixProgram>(pid, ends[0]);
}

}  // namespace bitlody::assistant

#endif
