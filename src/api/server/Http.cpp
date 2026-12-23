#include "api/server/Http.h"

#include "api/server/Text.h"

#include <cstddef>

namespace bitlody::server {

namespace {

// "localhost:8737" -> "localhost", "[::1]:8737" -> "[::1]"
std::string hostOf(std::string_view authority) {
    const std::size_t colon = authority.rfind(':');
    const bool port = colon != std::string_view::npos && authority.find_first_not_of("0123456789", colon + 1) == std::string_view::npos;
    return lowerCase(port ? authority.substr(0, colon) : authority);
}

bool isThisComputer(const std::string& host) { return host == "127.0.0.1" || host == "localhost" || host == "[::1]"; }

bool isLocalOrigin(std::string_view origin) {
    for (const std::string_view scheme : {"http://", "https://"})
        if (startsWith(origin, scheme)) return isThisComputer(hostOf(origin.substr(scheme.size())));
    return false;           // also "null", which sandboxed pages send
}

// Takes the same time wherever the first difference is, so that the token cannot be guessed bit by bit.
bool sameSecret(const std::string& a, const std::string& b) {
    unsigned difference = a.size() == b.size() ? 0u : 1u;
    for (std::size_t i = 0; i < a.size(); ++i) difference |= static_cast<unsigned char>(a[i]) ^ static_cast<unsigned char>(b.empty() ? 0 : b[i % b.size()]);
    return difference == 0;
}

}  // namespace

HttpAnswer textAnswer(int status, std::string text) {
    HttpAnswer a;
    a.status = status;
    a.type = "text/plain; charset=utf-8";
    a.body = std::move(text);
    return a;
}

HttpAnswer jsonAnswer(int status, std::string json) {
    HttpAnswer a;
    a.status = status;
    a.type = "application/json";
    a.body = std::move(json);
    return a;
}

std::optional<HttpAnswer> refusal(const HttpRequest& request, const std::string& token) {
    if (!isThisComputer(hostOf(request.header("Host")))) return textAnswer(403, "Bitlody only answers requests to 127.0.0.1.\n");
    // Clients ask here whether they have to log in with OAuth. "Not found" means no.
    if (startsWith(request.path, "/.well-known/")) return textAnswer(404, "Not found.\n");
    if (const std::string origin = request.header("Origin"); !origin.empty() && !isLocalOrigin(origin)) return textAnswer(403, "Bitlody does not answer web pages.\n");
    if (request.method == "GET" && request.path == "/") return std::nullopt;       // the page shows nothing secret
    const std::string authorization = request.header("Authorization");
    const bool bearer = authorization.size() > 7 && lowerCase(authorization.substr(0, 7)) == "bearer ";
    if (bearer && sameSecret(trimmed(authorization.substr(7)), token)) return std::nullopt;
    // Clients show this text to the user.
    auto a = textAnswer(401, std::string(bearer ? "Wrong token." : "Bitlody needs a token.") + " In Bitlody open Settings > AI and copy the setup command again.\n");
    a.headers.emplace_back("WWW-Authenticate", "Bearer");
    return a;
}

bool acceptsStream(const HttpRequest& request) { return lowerCase(request.header("Accept")).find("text/event-stream") != std::string::npos; }

std::string streamEvent(std::string_view data, std::string_view type) {
    std::string out;
    if (!type.empty()) out.append("event: ").append(type).append("\n");
    return out.append("data: ").append(data).append("\n\n");
}

}  // namespace bitlody::server
