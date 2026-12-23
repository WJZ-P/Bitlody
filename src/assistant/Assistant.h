#pragma once
// The assistant that is built into Bitlody: it talks with the user in the AI panel and works on the song with the same
// commands as everybody else. This class holds the conversation, asks a model (Provider), runs the tools the model
// calls, and asks the user before something dangerous. It knows nothing about the window. Message thread only;
// nothing here ever waits.
//
//     Assistant ai(session);
//     ai.changed.connect([&] { show(ai.conversation(), ai.status()); });
//     ai.send("Make the bass busier", {*subjectOf(song, editor, "c12")});
//
// Everything that one request does to the song is one undo step, made by the actor "Assistant".
#include "api/Session.h"
#include "assistant/ClaudeProgram.h"
#include "assistant/Conversation.h"
#include "assistant/HttpCall.h"
#include "assistant/Models.h"
#include "assistant/SecretStore.h"
#include "assistant/Tools.h"
#include "core/Signal.h"

#include <juce_events/juce_events.h>

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace bitlody { struct CallControl; }

namespace bitlody::assistant {

// Who answers.
enum class Service { none, claudeCode, claudeKey, other };

// Kept in the settings under "assistant"; keys are not part of it.
struct Setup {
    Service service = Service::none;
    std::string codeModel;                  // for Claude Code: "" (what it is set to), "opus", "sonnet", "haiku"
    std::string claudeModel = kDefaultClaude;
    std::string claudeAddress;              // empty: Anthropic itself
    std::string effort = "medium";          // "low" "medium" "high"
    std::string otherAddress, otherModel;   // "http://localhost:11434/v1", "qwen3:14b"

    std::string model() const { return service == Service::claudeCode ? codeModel : service == Service::claudeKey ? claudeModel : otherModel; }
    Json toJson() const;
    static Setup fromJson(const Json& j);
};

// What happens to edits.
enum class Mode {
    direct,                                 // they are made at once
    propose,                                // they become a proposal, which the user accepts or rejects
    ask                                     // the user is asked before every one
};

enum class Phase { idle, thinking, writing, preparing, acting, asking, retrying };

struct Question {
    Words title, detail;
    Words yes{"Allow", "允许"};
    bool danger = false;                    // something is lost
    bool canAlways = true;                  // "yes" can be given for the rest of the conversation
};
enum class Consent { once, always, no };

struct AssistantOptions {
    std::shared_ptr<SecretStore> secrets;                       // null: where the system keeps passwords; in memory for sessions without settings folder
    std::function<std::unique_ptr<Provider>()> makeProvider;    // null: as the setup says. For tests
    std::function<ClaudeProgram(const std::function<bool()>& stopped)> findProgram = findClaude;    // runs on another thread
};

class Assistant {
public:
    static constexpr const char* kName = "Assistant";           // its name in the history and the activity list

    explicit Assistant(Session& session, AssistantOptions options = {});
    ~Assistant();
    Assistant(const Assistant&) = delete;
    Assistant& operator=(const Assistant&) = delete;

    Signal<> changed;                       // anything below; while an answer comes in, many times a second

    // ---- Who answers
    const Setup& setup() const noexcept { return setup_; }
    void configure(Setup setup);
    bool isReady() const;                                       // send() has somebody to talk to
    void lookForClaude();                                       // is there a Claude Code on this computer?
    bool isLooking() const noexcept { return looking_; }
    const ClaudeProgram& claude() const noexcept { return claude_; }
    bool hasKey(Service service) const;                         // for the address in the setup
    // Tries the key, stores it when it works, and lets this service answer from now on.
    void useKey(Service service, const std::string& key, std::function<void(Result<void>)> done);
    void forgetKey(Service service);
    // The models that the other server has; `key` may be empty.
    void listModels(const std::string& address, const std::string& key, std::function<void(Result<std::vector<std::string>>)> done);

    // ---- The conversation
    const Conversation& conversation() const noexcept { return conversation_; }
    std::vector<ConversationStore::Info> conversations();       // about this song, the newest first
    void startNew();
    void open(const std::string& id);
    void remove(const std::string& id);
    void restore(Conversation conversation);                    // takes remove() back, and opens it
    // While the assistant is at work the text waits, and is handed over with the next answer of a tool.
    void send(const std::string& text, std::vector<Subject> subjects = {});
    void retry();                                               // goes on where a notice says that it can
    void stop();
    bool isBusy() const noexcept { return phase_ != Phase::idle; }
    Phase phase() const noexcept { return phase_; }
    Words status() const;                                       // "Write notes · Bass"
    const std::string& thought() const noexcept { return thought_; }        // the end of what the model says about its thinking

    // ---- Permission
    Mode mode() const;                                          // of this song
    void setMode(Mode mode);
    const Question* question() const noexcept { return question_ ? &*question_ : nullptr; }
    void answer(Consent consent);
    // Asked before an edit; true while the user drags something. Edits wait up to two seconds for the end of it.
    std::function<bool()> userIsBusy;

    // Calls that were refused only to be repeated with the consent of the user; the activity list leaves them out.
    bool isInternal(std::uint64_t activity) const { return repeated_.count(activity) > 0; }

    // Whether edits of a turn are still in the song, so that they can be taken back.
    bool canRevert(const Turn& turn) const;
    void revert(std::size_t turn);                          // problems are told by the session

private:
    struct Job {                            // one call of a tool
        ToolCall call;
        ToolDone done;
        std::set<std::string> allowed;      // questions that were answered with yes
        bool consent = false;               // the user knows what it does
        bool separated = false;
        int rounds = 0;
        std::size_t entry = 0;              // in the conversation, once it runs
        double since = 0.0;                 // waits for the user since then
    };
    class Delay;

    // Services
    static std::string keyName(const Setup& setup, Service service);
    void withKey(const std::string& name, std::function<void(std::optional<std::string>)> then);
    void withProvider(std::function<void(Result<void>)> then);
    void dropProvider();
    void readSetup();

    // Turns
    void giveSongKey();
    void openLatest();
    void songChanged(const DocumentChange& change);
    void beginTurn(std::size_t firstEntry);
    void addRequest(const std::string& text, const std::vector<Subject>& subjects);
    std::string contextFor(const std::vector<Subject>& subjects);
    void request();
    void replied(ModelReply reply);
    void failed(const Error& error);
    void answered(Json results);
    void finishTurn();
    void notice(const std::string& code, const std::string& text, bool canRetry);
    std::size_t addEntry(Entry entry);                      // what the user has written meanwhile stays at the end
    void setPhase(Phase phase, Words status);
    void save();

    // Tools
    void runTools(std::vector<ToolCall> calls);
    void addJob(ToolCall call, ToolDone done);
    void nextJob();
    void checkJob();
    void waitForUser();
    void runJob();
    void jobDone(CommandResult result, bool edits);
    void finishJob(ToolAnswer answer);
    void ask(Question question, std::string key);
    CommandResult runQuietly(const std::string& command, Json params);     // as the assistant, without an entry in the activity list
    const Proposal* openProposal() const;
    void openProposalForTurn();

    Session& session_;
    AssistantOptions options_;
    const Actor actor_;
    Setup setup_;
    std::string system_;
    Json tools_;
    std::map<std::string, std::string> keys_;               // read once from the store
    mutable std::map<std::string, bool> keyKnown_;
    Background search_;
    std::unique_ptr<HttpCall> check_;
    ClaudeProgram claude_;
    bool looking_ = false, looked_ = false;

    ConversationStore store_;
    std::string songKey_;                                   // of the song that the conversation is about; empty: it has none yet
    Conversation conversation_;
    std::unique_ptr<Provider> provider_;
    bool outdated_ = false;                                 // the setup is another one than when the provider was made
    Phase phase_ = Phase::idle;
    Words status_;
    std::string thought_;

    // The running turn
    std::uint64_t run_ = 0;                                 // what belongs to an earlier one is ignored
    Setup serving_;                                         // the setup when it began: who answers does not change in the middle
    std::size_t messagesBefore_ = 0;                        // where the request begins in the messages
    int requests_ = 0;
    std::size_t replyEntries_ = 0;                          // entries before the present answer began
    std::size_t replyEntry_ = 0;                            // the one that is being written
    bool newParagraph_ = true;
    std::vector<std::string> queued_;                       // written meanwhile, with their context
    std::vector<ToolCall> calls_;                           // of the last answer
    Json results_ = Json::array();
    std::deque<Job> jobs_;
    std::optional<Job> job_;
    std::shared_ptr<CallControl> control_;
    std::unique_ptr<Delay> delay_;
    std::optional<Question> question_;
    std::string questionKey_;
    std::set<std::string> agreed_;                          // for the rest of the conversation
    std::set<std::uint64_t> repeated_;
    std::vector<Connection> connections_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace bitlody::assistant
