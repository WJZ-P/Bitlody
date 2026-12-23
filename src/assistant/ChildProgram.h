#pragma once
// Runs another program without a window and reads what it prints, line by line, while it is at work. Deleting the
// object ends the program together with everything it has started.
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::assistant {

struct ProgramStart {
    std::string program;                    // full path
    std::vector<std::string> arguments;
    std::vector<std::pair<std::string, std::string>> environment;   // on top of that of Bitlody; an empty value takes the variable away
    std::string folder;                     // where it works; empty: where Bitlody does
    std::string input;                      // a file it reads as its standard input; empty: nothing to read
};

class ChildProgram {
public:
    struct Listener {                       // message thread
        std::function<void(const std::string&)> onLine;                         // of the standard output, UTF-8
        std::function<void(int exitCode, const std::string& errors)> onEnd;     // the last call. `errors`: the end of the error output. -1: it could not be started
    };
    ChildProgram(ProgramStart start, Listener listener);
    ~ChildProgram();
    ChildProgram(const ChildProgram&) = delete;
    ChildProgram& operator=(const ChildProgram&) = delete;

private:
    struct Shared;
    std::shared_ptr<Shared> shared_;
    std::shared_ptr<bool> alive_;
};

// For background threads: runs a program to its end and returns what it has printed. Nothing when it does not start,
// fails, takes longer than this, or when `stopped` becomes true.
std::optional<std::string> outputOf(const ProgramStart& start, int longestMs, const std::function<bool()>& stopped);

// What ChildProgram needs from the system; once in ChildProgram_posix.cpp and once in ChildProgram_win.cpp.
class RunningProgram {
public:
    // Null with a reason when it does not start. `errors`: file for its error output.
    static std::unique_ptr<RunningProgram> start(const ProgramStart& start, const std::string& errors, std::string& problem);
    virtual ~RunningProgram() = default;
    virtual int read(char* buffer, int size) = 0;   // waits for output; 0 when there will be no more
    virtual int wait() = 0;                         // for the end; returns the exit code
    virtual void end(bool atOnce) = 0;              // from any thread: asks it to stop, and wait() kills it when it does not listen
};

}  // namespace bitlody::assistant
