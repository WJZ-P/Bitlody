#pragma once
// GET / in a browser: how to connect an AI, and what AIs can do. Shows nothing secret and nothing about the
// song, because it is the one thing the server answers without a token.
#include "api/server/Core.h"

namespace bitlody::server {

HttpAnswer statusPage(const Core& core, const HttpRequest& request);

}  // namespace bitlody::server
