#pragma once
// A conversation with the assistant: what the user sees of it, what the model gets of it, and where it is kept.
#include "assistant/Chat.h"
#include "assistant/Subject.h"

#include <juce_core/juce_core.h>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace bitlody::assistant {

// One thing in the conversation, in the order it happened.
struct Entry {
    enum class Kind {
        user,                               // what the user wrote
        reply,                              // what the AI said, simple Markdown
        action,                             // a tool it used
        notice                              // what Bitlody has to say: stopped, no connection...
    };
    Kind kind = Kind::reply;
    std::string text;
    std::vector<Subject> subjects;          // user: what it was about
    bool waiting = false;                   // user: written while the AI was at work, not read yet

    // action
    std::string command;                    // "notes_write"
    Words title;                            // "Write notes · Bass"
    std::uint64_t activity = 0;             // in the activity list; only as long as the program runs
    bool running = false, ok = true;

    // notice; `text` is what the server said
    std::string code;                       // see Chat.h, and "stopped" "refused" "cut_off" "many_steps" "full"
    bool canRetry = false;
};

// What belongs to one request of the user.
struct Turn {
    double time = 0.0;
    std::size_t first = 0;                  // its first entry
    std::string step;                       // "u3": its edits in the history of the song; empty when there are none
    int edits = 0;
    std::string proposal;                   // "p2": where its edits went instead
    bool reverted = false;
    bool running = false;
    std::string model;
    Usage usage;
    double dollars = 0.0;
    bool priced = false;                    // false: nobody knows what it cost
    bool included = false;                  // part of a subscription
};

struct Conversation {
    std::string id;
    std::string title;                      // the beginning of the first request
    double time = 0.0;                      // when something was said last
    std::vector<Entry> entries;
    std::vector<Turn> turns;
    Json messages = Json::array();          // for the model, see Chat.h
    std::string session;                    // of a provider that remembers it by itself
    std::size_t told = 0;                   // how many messages that provider has heard

    bool empty() const noexcept { return entries.empty(); }
    // Without pictures, and with the answers of tools in short. The thinking of the model stays out, because it is only
    // good for the conversation exactly as it was.
    Json toJson() const;
    static std::optional<Conversation> fromJson(const Json& j);
};

// Thinking that the model must not get back.
void removeThinking(Json& messages);

// Keeps the conversations of every song in the settings folder. They are not part of the song file, which people
// give to others.
class ConversationStore {
public:
    explicit ConversationStore(juce::File folder) : folder_(std::move(folder)) {}      // an empty File: only in memory

    struct Info {
        std::string id, title;
        double time = 0.0;
        int turns = 0;
    };
    // `song` is any name that stays with the song; letters and digits only.
    std::vector<Info> list(const std::string& song);        // the newest first
    std::optional<Conversation> load(const std::string& song, const std::string& id);
    void save(const std::string& song, const Conversation& conversation);
    void remove(const std::string& song, const std::string& id);

private:
    juce::File fileOf(const std::string& song, const std::string& id) const { return folder_.getChildFile(juce::String(song)).getChildFile(juce::String(id) + ".json"); }
    void write(const std::string& song, const std::string& id, const Json& value);
    Json read(const std::string& song, const std::string& id);

    const juce::File folder_;
    std::map<std::string, std::string> memory_;     // "<song>/<id>" -> JSON
};

}  // namespace bitlody::assistant
