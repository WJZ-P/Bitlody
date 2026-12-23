#include "api/server/Clients.h"

#include "api/server/Text.h"

#include <algorithm>

namespace bitlody::server {

std::string clientName(const std::string& name, const std::string& title) {
    static constexpr struct { const char *start, *shown; } known[] = {
        {"claude-code", "Claude Code"}, {"claude-ai", "Claude"}, {"claude", "Claude"}, {"codex", "Codex"}, {"gemini-cli", "Gemini CLI"},
        {"cursor", "Cursor"}, {"visual studio code", "VS Code"}, {"vscode", "VS Code"}, {"github-copilot", "GitHub Copilot"}, {"bitlody-cli", "Command line"},
    };
    std::string shown = trimmed(withoutControls(title));
    if (shown.empty()) {
        shown = trimmed(withoutControls(name.substr(0, name.find(" (via "))));      // "claude-ai (via mcp-remote 0.19.1)"
        const std::string lower = lowerCase(shown);
        for (const auto& k : known)
            if (startsWith(lower, k.start)) {
                shown = k.shown;
                break;
            }
    }
    return shown.empty() ? "AI client" : shortened(shown, 60);
}

std::string ClientTable::freeName(const Entry& entry, double now) const {
    const auto taken = [&](const std::string& name) {
        return std::any_of(entries_.begin(), entries_.end(), [&](const Entry& e) {
            return e.named && !e.gone && e.client.name == name && e.key != entry.key && now - e.client.lastSeen < kRecentSeconds;
        });
    };
    std::string name = entry.base;
    for (int i = 2; taken(name); ++i) name = entry.base + " " + std::to_string(i);
    return name;
}

std::string ClientTable::seen(const Caller& caller, bool call, double now) {
    std::string name;
    bool visible = call;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        const std::string key = caller.key.empty() ? caller.name : caller.key;
        auto it = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.key == key; });
        if (it == entries_.end()) {
            static constexpr std::size_t kMost = 64;
            if (entries_.size() >= kMost)
                entries_.erase(std::min_element(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) { return a.client.lastSeen < b.client.lastSeen; }));
            Entry e;
            e.key = key;
            e.client.connectedAt = now;
            it = entries_.insert(entries_.end(), std::move(e));
            visible = true;
        }
        visible |= it->gone || now - it->client.lastSeen >= kRecentSeconds;
        it->gone = false;
        it->client.lastSeen = now;
        if (!it->named && !caller.name.empty()) it->base = it->client.name = caller.name;
        if (!caller.session.empty()) it->client.session = caller.session;
        if (!caller.version.empty()) it->client.version = caller.version;
        if (call) {
            ++it->client.calls;
            if (!it->named) {
                it->client.name = freeName(*it, now);
                it->named = true;
            }
        }
        name = it->client.name;
    }
    if (visible && changed) changed();
    return name;
}

void ClientTable::left(const std::string& key) {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        const auto it = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.key == key; });
        if (it == entries_.end() || it->gone) return;
        it->gone = true;
    }
    if (changed) changed();
}

std::vector<ApiClient> ClientTable::recent(double now) const {
    const std::lock_guard<std::mutex> lock(mutex_);
    std::vector<ApiClient> out;
    for (const auto& e : entries_)
        if (!e.gone && now - e.client.lastSeen < kRecentSeconds) out.push_back(e.client);
    return out;
}

}  // namespace bitlody::server
