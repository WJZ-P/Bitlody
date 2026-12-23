#include "api/commands/support/Rendering.h"

#include <juce_events/juce_events.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace bitlody::cmd {

namespace {

// Watches one render job. The callback of the job owns it, so it ends together with the job.
class Watch final : private juce::Timer {
public:
    explicit Watch(Stage stage) : stage_(std::move(stage)) {}
    void follow(std::shared_ptr<RenderJob> job) {
        if (finished_ || !job) return;
        job_ = std::move(job);
        startTimer(100);
    }
    void finish() {
        finished_ = true;
        stopTimer();
        job_.reset();
    }
    bool cancelled() const noexcept { return stage_.call->cancelled; }

private:
    void timerCallback() override {
        if (cancelled()) job_->cancelled = true;
        stage_.call->report(stage_.from + (stage_.to - stage_.from) * static_cast<double>(job_->progress.load()), stage_.text);
    }
    Stage stage_;
    std::shared_ptr<RenderJob> job_;
    bool finished_ = false;
};

}  // namespace

Error cancelledError() { return makeError("cancelled", "Stopped on request. Nothing was changed."); }

void renderSong(Session& session, RenderRequest request, Stage stage, std::function<void(Result<RenderResult>)> done) {
    if (stage.call->cancelled) {
        done(cancelledError());
        return;
    }
    const auto watch = std::make_shared<Watch>(std::move(stage));
    auto job = session.engine().render(std::move(request), [watch, done = std::move(done)](Result<RenderResult> r) {
        watch->finish();
        done(watch->cancelled() ? Result<RenderResult>(cancelledError()) : std::move(r));
    });
    watch->follow(std::move(job));
}

RenderRequest rangeRequest(const ProjectPtr& project, const Span& range, bool leadIn) {
    const TempoMap map(*project);
    RenderRequest r;
    r.project = project;
    r.start = range.start;
    r.end = range.end;
    r.tailSeconds = 0.0;
    if (const int bar = map.barIndexAt(range.start); leadIn && bar > 0) r.start = map.barStart(bar - 1);
    return r;
}

double leadInSeconds(const Project& project, const RenderRequest& request, const Span& range) {
    const TempoMap map(project);
    return map.ticksToSeconds(static_cast<double>(range.start)) - map.ticksToSeconds(static_cast<double>(request.start));
}

void dropFront(AudioData& audio, double seconds) {
    const auto frames = static_cast<std::ptrdiff_t>(std::clamp<double>(std::round(seconds * audio.sampleRate), 0.0, static_cast<double>(audio.frames())));
    if (frames == 0) return;
    for (auto& channel : audio.channels) channel.erase(channel.begin(), channel.begin() + frames);
}

}  // namespace bitlody::cmd
