#include "api/ApiServer.h"
#include "api/Session.h"

namespace bitlody {

std::unique_ptr<Session> createSession(SessionOptions options) {
    auto session = std::make_unique<Session>(std::move(options));
    registerSongCommands(session->commands());
    registerAppCommands(session->commands());
    const auto& o = session->options();
    if (o.startServer) session->setServer(std::make_shared<ApiServer>(*session, o.port > 0 ? o.port : session->settings().get("server.port", 8737)));
    return session;
}

}  // namespace bitlody
