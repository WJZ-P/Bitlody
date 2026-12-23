#pragma once
// The parts of the Model Context Protocol that the server and `bitlody-cli mcp` have in common: the
// versions, and the answers that need nothing but the texts of Bitlody. The bridge gives those itself when
// the app is not running. Header only, like Discovery.h.
#include "core/Json.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>

namespace bitlody::server {

// Two generations are in use. "Modern" requests stand on their own and carry version and client in
// params._meta; "legacy" ones follow an "initialize" and carry headers from it.
inline constexpr const char* kModernVersion = "2026-07-28";
inline constexpr const char* kLegacyVersions[] = {"2025-11-25", "2025-06-18", "2025-03-26"};     // the first one is offered when a client wants another
inline constexpr const char* kMetaPrefix = "io.modelcontextprotocol/";

inline bool isLegacyVersion(const std::string& version) {
    return std::any_of(std::begin(kLegacyVersions), std::end(kLegacyVersions), [&](const char* v) { return version == v; });
}

// A member of params._meta that belongs to the protocol; null when it is missing.
inline Json metaValue(const Json& params, const std::string& key) {
    if (!params.is_object()) return {};
    const auto meta = params.find("_meta");
    if (meta == params.end() || !meta->is_object()) return {};
    const auto value = meta->find(kMetaPrefix + key);
    return value == meta->end() ? Json() : *value;
}
inline bool isModern(const Json& params) { return !metaValue(params, "protocolVersion").is_null(); }

inline Json serverInfo() { return {{"name", "bitlody"}, {"title", "Bitlody"}, {"version", BITLODY_VERSION}}; }

// Adds what every modern result has. `lasting`: lists, which clients may cache; "0" makes them ask again,
// which costs nothing on the same computer and is always right.
inline Json resultMessage(const Json& id, Json result, bool modern, bool lasting = false) {
    if (modern) {
        Json full = {{"resultType", "complete"}};
        full.update(result);
        if (lasting) {
            full["ttlMs"] = 0;
            full["cacheScope"] = "private";
        }
        full["_meta"] = {{std::string(kMetaPrefix) + "serverInfo", serverInfo()}};
        result = std::move(full);
    }
    return {{"jsonrpc", "2.0"}, {"id", id}, {"result", std::move(result)}};
}

// `id` null: nobody knows which request it was, and then the member is left out.
inline Json errorMessage(const Json& id, int code, const std::string& text, Json data = {}) {
    Json e = {{"code", code}, {"message", text}};
    if (!data.is_null()) e["data"] = std::move(data);
    Json out = {{"jsonrpc", "2.0"}};
    if (!id.is_null()) out["id"] = id;
    out["error"] = std::move(e);
    return out;
}

inline Json capabilities() { return {{"tools", Json::object()}, {"resources", Json::object()}, {"prompts", Json::object()}}; }

inline Json initializeResult(const std::string& wantedVersion, const std::string& instructions) {
    return {{"protocolVersion", isLegacyVersion(wantedVersion) ? wantedVersion : std::string(kLegacyVersions[0])}, {"capabilities", capabilities()}, {"serverInfo", serverInfo()}, {"instructions", instructions}};
}
inline Json discoverResult(const std::string& instructions) { return {{"supportedVersions", {kModernVersion}}, {"capabilities", capabilities()}, {"instructions", instructions}}; }

// The member of `params` that the header "Mcp-Name" repeats; null when the method has none.
inline const char* namedBy(std::string_view method) {
    return method == "tools/call" || method == "prompts/get" ? "name" : method == "resources/read" ? "uri" : nullptr;
}

}  // namespace bitlody::server
