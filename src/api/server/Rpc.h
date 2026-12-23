#pragma once
// JSON-RPC 2.0 on POST /rpc, for scripts and bitlody-cli. The method is the name of a command:
//   > {"jsonrpc":"2.0","id":1,"method":"track_add","params":{"name":"Bass"}}
//   < {"jsonrpc":"2.0","id":1,"result":{"data":{"track":"t2"},"text":"...","warnings":["..."]}}
//   < {"jsonrpc":"2.0","id":1,"error":{"code":-32602,"message":"...","data":{"code":"invalid_params","hint":"..."}}}
// Pictures come as "images": [{"mimeType","data" (base64),"caption"}]. A list of requests runs in order and
// is answered by a list. Clients that accept text/event-stream see the progress of long commands.
#include "api/server/Core.h"

namespace bitlody::server {

HttpAnswer answerRpc(const CorePtr& core, const HttpRequest& request);

// GET /status: who runs here. bitlody-cli uses it to tell a live server from the file of a dead one, and to
// say that it is still there.
HttpAnswer answerStatus(const CorePtr& core, const HttpRequest& request);

// GET /events: what happens in the app, as server-sent events. "?types=song,transport" leaves out the rest.
HttpAnswer answerEvents(const CorePtr& core, const HttpRequest& request);

}  // namespace bitlody::server
