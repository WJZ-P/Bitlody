#include "assistant/Conversation.h"

#include "api/server/Discovery.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace bitlody::assistant {

namespace {

constexpr const char* kIndex = "index";
constexpr const char* kKinds[] = {"user", "reply", "action", "notice"};
constexpr std::size_t kMostConversations = 60;

Json toJson(const Entry& e) {
    Json j = {{"kind", kKinds[static_cast<std::size_t>(e.kind)]}};
    if (!e.text.empty()) j["text"] = e.text;
    for (const auto& s : e.subjects) j["subjects"].push_back(s.toJson());
    if (!e.command.empty()) j["command"] = e.command;
    if (!e.title.empty()) j["title"] = Json::array({Json(e.title.en), Json(e.title.zh)});
    if (!e.ok) j["ok"] = false;
    if (!e.code.empty()) j["code"] = e.code;
    return j;
}

std::optional<Entry> entryFrom(const Json& j) {
    const auto* const kind = std::find(std::begin(kKinds), std::end(kKinds), textOf(j, "kind"));
    if (kind == std::end(kKinds)) return std::nullopt;
    Entry e;
    e.kind = static_cast<Entry::Kind>(kind - std::begin(kKinds));
    e.text = textOf(j, "text");
    for (const auto& s : memberOf(j, "subjects"))
        if (auto subject = Subject::fromJson(s)) e.subjects.push_back(std::move(*subject));
    e.command = textOf(j, "command");
    if (const Json& title = memberOf(j, "title"); title.is_array() && title.size() == 2 && title[0].is_string() && title[1].is_string()) e.title = {title[0].get<std::string>(), title[1].get<std::string>()};
    e.ok = memberOf(j, "ok") != Json(false);
    e.code = textOf(j, "code");
    return e;
}

Json toJson(const Turn& t) {
    return {{"time", t.time}, {"first", t.first}, {"edits", t.edits}, {"model", t.model}, {"input", t.usage.input}, {"cacheRead", t.usage.cacheRead}, {"cacheWrite", t.usage.cacheWrite},
            {"output", t.usage.output}, {"dollars", roundTo(t.dollars, 6)}, {"priced", t.priced}, {"included", t.included}};
}

Turn turnFrom(const Json& j) {
    Turn t;
    t.time = numberOf(j, "time");
    t.first = static_cast<std::size_t>(std::max(0.0, numberOf(j, "first")));
    t.edits = static_cast<int>(numberOf(j, "edits"));
    t.model = textOf(j, "model");
    t.usage = {countOf(j, "input"), countOf(j, "cacheRead"), countOf(j, "cacheWrite"), countOf(j, "output")};
    t.dollars = numberOf(j, "dollars");
    t.priced = memberOf(j, "priced") == Json(true);
    t.included = memberOf(j, "included") == Json(true);
    return t;
}

bool isThinking(const Json& block) {
    const std::string type = textOf(block, "type");
    return type == "thinking" || type == "redacted_thinking" || type == "fallback";
}

// What is worth keeping of the messages.
Json condensed(const Json& messages) {
    static constexpr std::size_t kMostAnswer = 1500;
    Json out = messages;
    removeThinking(out);
    for (auto& m : out)
        for (auto& block : m["content"]) {
            if (textOf(block, "type") != "tool_result") continue;
            std::string text;
            for (const auto& part : memberOf(block, "content")) {
                if (!text.empty()) text += "\n";
                text += textOf(part, "type") == "text" ? textOf(part, "text") : "(a picture)";
            }
            block["content"] = Json::array({Json{{"type", "text"}, {"text", text.empty() ? "ok" : shortened(text, kMostAnswer)}}});
        }
    return out;
}

}  // namespace

void removeThinking(Json& messages) {
    Json out = Json::array();
    for (auto& m : messages) {
        Json kept = Json::array();
        for (auto& block : m["content"])
            if (!isThinking(block)) kept.push_back(std::move(block));
        if (kept.empty()) continue;         // the model does not take empty messages
        m["content"] = std::move(kept);
        out.push_back(std::move(m));
    }
    messages = std::move(out);
}

Json Conversation::toJson() const {
    Json list = Json::array(), rounds = Json::array();
    for (const auto& e : entries) list.push_back(assistant::toJson(e));
    for (const auto& t : turns) rounds.push_back(assistant::toJson(t));
    return {{"id", id}, {"title", title}, {"time", time}, {"session", session}, {"told", told}, {"entries", std::move(list)}, {"turns", std::move(rounds)}, {"messages", condensed(messages)}};
}

std::optional<Conversation> Conversation::fromJson(const Json& j) {
    Conversation c;
    c.id = textOf(j, "id");
    if (c.id.empty()) return std::nullopt;
    c.title = textOf(j, "title");
    c.time = numberOf(j, "time");
    c.session = textOf(j, "session");
    for (const auto& e : memberOf(j, "entries"))
        if (auto entry = entryFrom(e)) c.entries.push_back(std::move(*entry));
    for (const auto& t : memberOf(j, "turns")) {
        Turn turn = turnFrom(t);
        if (turn.first < c.entries.size()) c.turns.push_back(std::move(turn));
    }
    for (const auto& m : memberOf(j, "messages"))
        if (memberOf(m, "content").is_array() && !textOf(m, "role").empty()) c.messages.push_back(m);
    c.told = std::min(static_cast<std::size_t>(std::max(0.0, numberOf(j, "told"))), c.messages.size());
    return c;
}

// -------------------------------------------------------------------------------------------- store
Json ConversationStore::read(const std::string& song, const std::string& id) {
    if (folder_ == juce::File()) {
        const auto it = memory_.find(song + "/" + id);
        return it == memory_.end() ? Json() : parseJson(it->second);
    }
    return parseJson(fromJuce(fileOf(song, id).loadFileAsString()));
}

void ConversationStore::write(const std::string& song, const std::string& id, const Json& value) {
    if (folder_ == juce::File()) memory_[song + "/" + id] = dump(value);
    else server::writePrivateFile(fileOf(song, id), dump(value));
}

std::vector<ConversationStore::Info> ConversationStore::list(const std::string& song) {
    std::vector<Info> out;
    const Json index = read(song, kIndex);
    for (const auto& c : memberOf(index, "conversations"))
        if (std::string id = textOf(c, "id"); !id.empty()) out.push_back({std::move(id), textOf(c, "title"), numberOf(c, "time"), static_cast<int>(numberOf(c, "turns"))});
    std::stable_sort(out.begin(), out.end(), [](const Info& a, const Info& b) { return a.time > b.time; });
    return out;
}

std::optional<Conversation> ConversationStore::load(const std::string& song, const std::string& id) { return Conversation::fromJson(read(song, id)); }

namespace {
Json indexOf(const std::vector<ConversationStore::Info>& all) {
    Json list = Json::array();
    for (const auto& c : all) list.push_back({{"id", c.id}, {"title", c.title}, {"time", c.time}, {"turns", c.turns}});
    return Json{{"conversations", std::move(list)}};
}
}  // namespace

void ConversationStore::save(const std::string& song, const Conversation& conversation) {
    write(song, conversation.id, conversation.toJson());
    auto all = list(song);
    all.erase(std::remove_if(all.begin(), all.end(), [&](const Info& c) { return c.id == conversation.id; }), all.end());
    all.insert(all.begin(), Info{conversation.id, conversation.title, conversation.time, static_cast<int>(conversation.turns.size())});
    while (all.size() > kMostConversations) {
        const std::string oldest = all.back().id;
        all.pop_back();
        if (folder_ == juce::File()) memory_.erase(song + "/" + oldest);
        else fileOf(song, oldest).deleteFile();
    }
    write(song, kIndex, indexOf(all));
}

void ConversationStore::remove(const std::string& song, const std::string& id) {
    auto all = list(song);
    all.erase(std::remove_if(all.begin(), all.end(), [&](const Info& c) { return c.id == id; }), all.end());
    write(song, kIndex, indexOf(all));
    if (folder_ == juce::File()) memory_.erase(song + "/" + id);
    else fileOf(song, id).deleteFile();
}

}  // namespace bitlody::assistant
