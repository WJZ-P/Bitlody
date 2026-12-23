#include "api/ApiServer.h"
#include "api/Session.h"

namespace bitlody {

std::unique_ptr<Session> createSession(SessionOptions options) {
    auto session = std::make_unique<Session>(std::move(options));
    registerSongCommands(session->commands());
    registerAppCommands(session->commands());
    const auto& o = session->options();
    // Who has switched the connection for other programs off wants it to stay off.
    if (o.startServer && session->settings().get("server.enabled", true)) session->setServer(std::make_shared<ApiServer>(*session, o.port > 0 ? o.port : session->settings().get("server.port", 8737)));
    return session;
}

}  // namespace bitlody
