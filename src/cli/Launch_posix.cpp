#include <juce_core/juce_core.h>

#if !JUCE_WINDOWS

#include "cli/Launch.h"

#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstddef>

#if JUCE_MAC
 #include <crt_externs.h>
#else
extern char** environ;
#endif

namespace bitlody::cli {

namespace {

char** environmentOfThis() {
   #if JUCE_MAC
    return *_NSGetEnviron();
   #else
    return environ;
   #endif
}

pid_t spawn(const std::string& program, const std::vector<std::string>& arguments) {
    std::vector<char*> argv = {const_cast<char*>(program.c_str())};
    for (const auto& a : arguments) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);

    // The AI client waits until everybody has closed the pipes it gave us, so the new program must not have them.
    posix_spawn_file_actions_t files;
    posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_addopen(&files, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&files, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&files, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
    short flags = 0;
   #ifdef POSIX_SPAWN_SETSID
    flags = static_cast<short>(flags | POSIX_SPAWN_SETSID);         // Ctrl+C in the terminal is not meant for it
   #endif
   #ifdef POSIX_SPAWN_CLOEXEC_DEFAULT
    flags = static_cast<short>(flags | POSIX_SPAWN_CLOEXEC_DEFAULT);
   #endif
    posix_spawnattr_setflags(&attributes, flags);
    pid_t pid = 0;
    const bool started = posix_spawn(&pid, program.c_str(), &files, &attributes, argv.data(), environmentOfThis()) == 0;
    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&files);
    return started ? pid : 0;
}

}  // namespace

bool startDetached(const std::string& program, const std::vector<std::string>& arguments) {
    static const std::string kBundle = ".app";
    if (program.size() < kBundle.size() || program.compare(program.size() - kBundle.size(), kBundle.size(), kBundle) != 0) return spawn(program, arguments) > 0;

    // "open" ends as soon as macOS has taken over. With arguments of its own the app is another one than
    // the one that may be running already.
    std::vector<std::string> open = {"-g"};
    if (!arguments.empty()) open.push_back("-n");
    open.insert(open.end(), {"-a", program});
    if (!arguments.empty()) open.push_back("--args");
    open.insert(open.end(), arguments.begin(), arguments.end());
    const pid_t pid = spawn("/usr/bin/open", open);
    int status = 0;
    return pid > 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

}  // namespace bitlody::cli

#endif
