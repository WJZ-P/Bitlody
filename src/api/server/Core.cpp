#include "api/server/Core.h"

#include "api/server/AppState.h"
#include "api/server/Text.h"

#include <juce_events/juce_events.h>

#include <algorithm>
#include <mutex>
#include <utility>

namespace bitlody::server {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

Core::Core(Session& s)
    : session(&s), catalog(s.commands()), instance(randomHex(8)),
      patience(static_cast<int>(1000.0 * std::clamp(s.settings().get("server.patience", 45.0), 0.1, 3600.0))) {}

void startCommand(const CorePtr& core, const std::shared_ptr<Call>& call, Request request) {
    const auto render = request.render;
    call->closing = [render] { return render(makeError("closing", "Bitlody is closing. Nothing was changed.")); };
    core->calls.add(call, request.key);
    const bool posted = !core->closing && juce::MessageManager::callAsync([core, call, request = std::move(request)]() mutable {
        if (core->closing || call->abandoned()) return;     // closing: everybody has been answered already
        call->started = true;
        const CurrentCallScope scope(call->control);
        runForAi(*core->session, Actor::ai(request.client), request.command, std::move(request.params), [core, call, render = request.render](CommandResult r) {
            const auto result = std::make_shared<CommandResult>(std::move(r));
            if (call->finish([result, render] { return render(*result); })) return;
            // The caller was told to come back later.
            if (core->closing || call->control->cancelled) return;
            if (AppState* state = AppState::of(*core->session)) state->keepResult(call->control->activity, std::move(*result));
        });
    });
    // Either closeAll() has seen this call, or `closing` was set before it was added.
    if (!posted || core->closing) call->finish(call->closing);
}

void sendProgress(const std::shared_ptr<Call>& call, std::function<Json(double, const std::string&)> message) {
    struct Sent {
        std::mutex mutex;                   // commands report from any thread
        double percent = -1.0;
        Clock::time_point time{};
    };
    const auto sent = std::make_shared<Sent>();
    const std::weak_ptr<Call> weak = call;  // the call owns this function
    call->control->onProgress = [weak, sent, message = std::move(message)](double fraction, const std::string& text) {
        const auto target = weak.lock();
        if (!target) return;
        const double percent = roundTo(std::min(fraction, 1.0) * 100.0, 1);
        {
            const std::lock_guard<std::mutex> lock(sent->mutex);
            if (percent <= sent->percent || Clock::now() - sent->time < 200ms) return;
            sent->percent = percent;
            sent->time = Clock::now();
            target->notify(message(percent, text));     // inside the lock, or a smaller value could overtake
        }
    };
}

HttpAnswer waitFor(const HttpRequest& request, Waiting w) {
    const auto start = Clock::now();
    const bool mayStream = acceptsStream(request);
    const auto over = [start](std::optional<std::chrono::milliseconds> limit) { return limit && Clock::now() - start >= *limit; };

    std::string early;                      // progress before it was clear that this becomes a stream
    const auto streamFrom = start + 250ms;
    while (!mayStream || (Clock::now() < streamFrom && early.empty())) {
        auto ready = w.call->take(mayStream ? std::chrono::ceil<std::chrono::milliseconds>(streamFrom - Clock::now()) : 100ms);
        if (ready.reply) {
            const std::string answer = dump((*ready.reply)());
            if (!mayStream || (early.empty() && ready.messages.empty())) return jsonAnswer(200, answer);
            for (const auto& m : ready.messages) early += streamEvent(dump(m));
            HttpAnswer a;                   // the messages would be lost in a plain answer
            a.type = "text/event-stream";
            a.body = early + streamEvent(answer);
            return a;
        }
        for (const auto& m : ready.messages) early += streamEvent(dump(m));
        if (w.hangUpStops && request.gone()) w.call->abandon();
        if (w.call->abandoned()) return textAnswer(202, {});
        if (over(w.patience) && w.call->leave()) return jsonAnswer(200, dump(w.stillRunning()));
    }

    HttpAnswer a;
    a.type = "text/event-stream";
    a.headers = {{"Cache-Control", "no-cache"}, {"X-Accel-Buffering", "no"}};
    a.stream = [w, over, out = std::move(early), last = Clock::now()](const HttpAnswer::Write& write) mutable {
        auto ready = out.empty() ? w.call->take(200ms) : Call::Ready{};
        for (const auto& m : ready.messages) out += streamEvent(dump(m));
        bool more = true;
        if (ready.reply) {
            out += streamEvent(dump((*ready.reply)()));
            more = false;
        } else if (w.call->abandoned()) {
            return false;                   // cancelled: the client expects no answer
        } else if (over(w.patience) && w.call->leave()) {
            out += streamEvent(dump(w.stillRunning()));
            more = false;
        }
        if (out.empty() && Clock::now() - last > 15s) out = ":\n\n";     // a sign of life; clients give up without one
        if (out.empty()) return true;
        last = Clock::now();
        return write(std::exchange(out, {})) && more;
    };
    a.dropped = [w] {
        if (w.hangUpStops) w.call->abandon();
    };
    return a;
}

}  // namespace bitlody::server
