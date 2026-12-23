#pragma once
// Rendering in the background for commands that take long: passes the progress on to the caller and stops
// when the caller gives up.
//
//     c.runAsync = [](CommandContext& context, const Args& args, CommandDone done) {
//         const auto call = currentCall();
//         renderSong(context.session, request, {call, 0.0, 0.9, "rendering"}, [done](Result<RenderResult> r) { ... });
//     };
#include "api/ApiServer.h"
#include "api/Session.h"
#include "api/commands/support/Reading.h"

#include <functional>
#include <memory>
#include <string>

namespace bitlody::cmd {

using CallPtr = std::shared_ptr<CallControl>;

// The part of the work that a step stands for: it moves the progress of the call from `from` to `to`.
struct Stage {
    CallPtr call;
    double from = 0.0, to = 1.0;
    std::string text;                   // "rendering"
};

// `done` runs on the message thread, possibly before this returns. It gets the error "cancelled" when the
// caller has given up.
void renderSong(Session& session, RenderRequest request, Stage stage, std::function<void(Result<RenderResult>)> done);

Error cancelledError();

// A request for these bars. With `leadIn` the engine starts one bar earlier, so that tails and long notes from
// before are heard as in the song; cut that part off with dropLeadIn().
RenderRequest rangeRequest(const ProjectPtr& project, const Span& range, bool leadIn);
double leadInSeconds(const Project& project, const RenderRequest& request, const Span& range);
void dropFront(AudioData& audio, double seconds);

}  // namespace bitlody::cmd
