#include <juce_core/juce_core.h>

#if !JUCE_WINDOWS

#include "Child.h"

#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <mutex>
#include <thread>

#if JUCE_MAC
 #include <crt_externs.h>
#else
extern char** environ;
#endif

namespace bitlody::test {

struct Child::Impl {
    pid_t pid = 0;
    int input = -1;
    mutable std::mutex mutex;
    std::string out, err;
    std::optional<int> code;
    std::vector<std::thread> threads;

    void readAll(int from, std::string& to) {
        char buffer[4096];
        for (ssize_t n; (n = ::read(from, buffer, sizeof(buffer))) > 0;) {
            const std::lock_guard<std::mutex> lock(mutex);
            to.append(buffer, static_cast<std::size_t>(n));
        }
        ::close(from);
    }
};

Child::Child(const std::string& program, const std::vector<std::string>& arguments, const std::map<std::string, std::string>& environment) : impl_(std::make_unique<Impl>()) {
    ::signal(SIGPIPE, SIG_IGN);         // writing to a program that has ended is an error here, not the end of the tests
    int in[2], out[2], err[2];
    if (::pipe(in) != 0 || ::pipe(out) != 0 || ::pipe(err) != 0) return;
    for (const int own : {in[1], out[0], err[0]}) ::fcntl(own, F_SETFD, FD_CLOEXEC);

    std::vector<std::string> words = {program}, variables;
    words.insert(words.end(), arguments.begin(), arguments.end());
   #if JUCE_MAC
    char** old = *_NSGetEnviron();
   #else
    char** old = environ;
   #endif
    for (; *old; ++old) {
        const std::string variable = *old;
        if (environment.count(variable.substr(0, variable.find('='))) == 0) variables.push_back(variable);
    }
    for (const auto& [name, value] : environment) variables.push_back(name + "=" + value);
    const auto pointers = [](std::vector<std::string>& texts) {
        std::vector<char*> p;
        for (auto& t : texts) p.push_back(t.data());
        p.push_back(nullptr);
        return p;
    };
    auto argv = pointers(words), env = pointers(variables);

    posix_spawn_file_actions_t files;
    posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_adddup2(&files, in[0], STDIN_FILENO);
    posix_spawn_file_actions_adddup2(&files, out[1], STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&files, err[1], STDERR_FILENO);
    for (const int end : {in[0], out[1], err[1]}) posix_spawn_file_actions_addclose(&files, end);
    if (posix_spawn(&impl_->pid, program.c_str(), &files, nullptr, argv.data(), env.data()) != 0) impl_->pid = 0;
    posix_spawn_file_actions_destroy(&files);
    for (const int end : {in[0], out[1], err[1]}) ::close(end);
    impl_->input = in[1];
    auto* self = impl_.get();
    self->threads.emplace_back([self, from = err[0]] { self->readAll(from, self->err); });
    self->threads.emplace_back([self, from = out[0]] {
        self->readAll(from, self->out);
        int status = 0;
        if (self->pid <= 0 || ::waitpid(self->pid, &status, 0) != self->pid) return;
        const std::lock_guard<std::mutex> lock(self->mutex);
        self->code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    });
}

Child::~Child() {
    closeInput();
    kill();
    for (auto& t : impl_->threads) t.join();
}

bool Child::started() const { return impl_->pid > 0; }

bool Child::write(const std::string& text) {
    std::size_t done = 0;
    while (done < text.size()) {
        const ssize_t n = ::write(impl_->input, text.data() + done, text.size() - done);
        if (n <= 0) return false;
        done += static_cast<std::size_t>(n);
    }
    return true;
}

void Child::closeInput() {
    if (impl_->input >= 0) ::close(impl_->input);
    impl_->input = -1;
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
    if (impl_->pid > 0 && !exitCode()) ::kill(impl_->pid, SIGKILL);
}

}  // namespace bitlody::test

#endif
