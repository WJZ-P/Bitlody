#include "assistant/ChildProgram.h"

#include "assistant/Text.h"

#include <juce_events/juce_events.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace bitlody::assistant {

// Outlives the ChildProgram for a moment: a program that has been told to stop may need a second, and the window
// must not wait for it.
struct ChildProgram::Shared {
    ProgramStart start;
    Listener listener;                      // message thread only
    std::weak_ptr<bool> alive;
    std::atomic<bool> stopping{false};
    std::mutex mutex;
    std::unique_ptr<RunningProgram> running;

    static void post(const std::shared_ptr<Shared>& self, std::function<void(const Listener&)> tell) {
        if (self->stopping) return;
        juce::MessageManager::callAsync([self, tell = std::move(tell)] {
            if (self->alive.lock()) tell(self->listener);
        });
    }

    static void run(const std::shared_ptr<Shared>& self) {
        const juce::File errorFile = juce::File::createTempFile("txt");
        std::string problem;
        {
            const std::lock_guard<std::mutex> lock(self->mutex);
            if (self->stopping) return;
            self->running = RunningProgram::start(self->start, fromJuce(errorFile.getFullPathName()), problem);
        }
        if (!self->running) {
            post(self, [problem](const Listener& l) { if (l.onEnd) l.onEnd(-1, problem); });
            return;
        }
        std::string line;
        char buffer[4096];
        for (int size = 0; (size = self->running->read(buffer, sizeof(buffer))) > 0;) {
            for (int i = 0; i < size; ++i) {
                if (buffer[i] != '\n') {
                    if (buffer[i] != '\r') line += buffer[i];
                    continue;
                }
                post(self, [line](const Listener& l) { if (l.onLine) l.onLine(line); });
                line.clear();
            }
        }
        if (!line.empty()) post(self, [line](const Listener& l) { if (l.onLine) l.onLine(line); });
        const int code = self->running->wait();
        std::string errors = trimmed(fromJuce(errorFile.loadFileAsString()));
        errorFile.deleteFile();
        static constexpr std::size_t kMost = 2000;
        if (errors.size() > kMost) errors = errors.substr(errors.find('\n', errors.size() - kMost) + 1);
        post(self, [code, errors](const Listener& l) { if (l.onEnd) l.onEnd(code, errors); });
    }
};

ChildProgram::ChildProgram(ProgramStart start, Listener listener) : shared_(std::make_shared<Shared>()), alive_(std::make_shared<bool>(true)) {
    shared_->start = std::move(start);
    shared_->listener = std::move(listener);
    shared_->alive = alive_;
    std::thread([shared = shared_] { Shared::run(shared); }).detach();
}

ChildProgram::~ChildProgram() {
    alive_.reset();
    shared_->stopping = true;
    const std::lock_guard<std::mutex> lock(shared_->mutex);
    if (shared_->running) shared_->running->end(false);
}

std::optional<std::string> outputOf(const ProgramStart& start, int longestMs, const std::function<bool()>& stopped) {
    const juce::File errorFile = juce::File::createTempFile("txt");
    std::string problem, output;
    const auto running = RunningProgram::start(start, fromJuce(errorFile.getFullPathName()), problem);
    if (!running) return std::nullopt;

    std::mutex mutex;
    std::condition_variable changed;
    bool over = false, late = false;
    std::thread watch([&] {
        static constexpr int kStep = 50;
        std::unique_lock<std::mutex> lock(mutex);
        for (int waited = 0; waited < longestMs && !(stopped && stopped()); waited += kStep)
            if (changed.wait_for(lock, std::chrono::milliseconds(kStep), [&] { return over; })) return;
        late = true;
        running->end(true);
    });
    char buffer[1024];
    for (int size = 0; (size = running->read(buffer, sizeof(buffer))) > 0;) output.append(buffer, static_cast<std::size_t>(size));
    const int code = running->wait();
    {
        const std::lock_guard<std::mutex> lock(mutex);
        over = true;
    }
    changed.notify_all();
    watch.join();
    errorFile.deleteFile();
    if (code != 0 || late) return std::nullopt;
    return output;
}

}  // namespace bitlody::assistant
