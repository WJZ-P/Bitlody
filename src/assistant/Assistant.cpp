#include "assistant/Assistant.h"

#include "api/ApiServer.h"
#include "assistant/AnthropicProvider.h"
#include "assistant/ClaudeCodeProvider.h"
#include "assistant/OpenAiProvider.h"
#include "assistant/Prompt.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <thread>
#include <utility>

namespace bitlody::assistant {

namespace {

constexpr int kMostRequests = 50;           // of one turn; then the user decides whether it goes on
constexpr const char* kSetting = "assistant";

template <class E, std::size_t N>
E fromName(const char* const (&names)[N], const std::string& name, E fallback) {
    const auto it = std::find(std::begin(names), std::end(names), name);
    return it == std::end(names) ? fallback : static_cast<E>(it - std::begin(names));
}

constexpr const char* kServices[] = {"none", "claude_code", "claude", "other"};
constexpr const char* kModes[] = {"direct", "propose", "ask"};

// "https://api.example.com:8443/v1" -> "api.example.com:8443"
std::string hostOf(const std::string& address) {
    const auto scheme = address.find("://");
    const std::string rest = trimmed(scheme == std::string::npos ? address : address.substr(scheme + 3));
    return lowerCase(rest.substr(0, rest.find('/')));
}

// The name under which the conversations about this song are kept; empty when there are none yet.
std::string keyOf(const Project& song) { return textOf(memberOf(*song.viewState, kSetting), "key"); }

Json textMessage(const char* role, const std::string& text) { return {{"role", role}, {"content", Json::array({Json{{"type", "text"}, {"text", text}}})}}; }

std::vector<ToolCall> callsIn(const Json& content) {
    std::vector<ToolCall> calls;
    for (const auto& block : content) {
        if (textOf(block, "type") != "tool_use") continue;
        ToolCall c;
        c.id = textOf(block, "id");
        c.name = textOf(block, "name");
        c.input = memberOf(block, "input");
        c.unreadable = textOf(c.input, "INVALID_JSON");
        calls.push_back(std::move(c));
    }
    return calls;
}

Json resultBlock(const std::string& id, const ToolAnswer& answer) {
    Json block = {{"type", "tool_result"}, {"tool_use_id", id}, {"content", answer.content}};
    if (answer.failed) block["is_error"] = true;
    return block;
}

}  // namespace

// ------------------------------------------------------------------------------------------- setup
Json Setup::toJson() const {
    return {{"service", kServices[static_cast<std::size_t>(service)]}, {"codeModel", codeModel}, {"claudeModel", claudeModel}, {"claudeAddress", claudeAddress},
            {"effort", effort}, {"otherAddress", otherAddress}, {"otherModel", otherModel}};
}

Setup Setup::fromJson(const Json& j) {
    Setup s;
    s.service = fromName(kServices, textOf(j, "service"), Service::none);
    s.codeModel = textOf(j, "codeModel");
    if (const std::string model = textOf(j, "claudeModel"); !model.empty()) s.claudeModel = model;
    s.claudeAddress = textOf(j, "claudeAddress");
    if (const std::string effort = textOf(j, "effort"); effort == "low" || effort == "medium" || effort == "high") s.effort = effort;
    s.otherAddress = textOf(j, "otherAddress");
    s.otherModel = textOf(j, "otherModel");
    return s;
}

class Assistant::Delay final : private juce::Timer {
public:
    Delay(int milliseconds, std::function<void()> fn) : fn_(std::move(fn)) { startTimer(milliseconds); }
    ~Delay() override { stopTimer(); }

private:
    void timerCallback() override {
        stopTimer();
        const auto fn = std::move(fn_);     // it may replace this object
        fn();
    }
    std::function<void()> fn_;
};

Assistant::Assistant(Session& session, AssistantOptions options)
    : session_(session), options_(std::move(options)), actor_(Actor::ai(kName)), system_(systemPrompt()), tools_(toolDefinitions(session.commands())),
      store_(session.options().settingsDir == juce::File() ? juce::File() : session.options().settingsDir.getChildFile("Conversations")) {
    if (!options_.secrets && session.options().settingsDir != juce::File()) options_.secrets = systemSecrets();
    if (!options_.secrets) options_.secrets = memorySecrets();
    readSetup();
    connections_.push_back(session.settings().changed.connect([this](const std::string& key) {
        if (key == kSetting && Setup::fromJson(session_.settings().all().value(kSetting, Json::object())).toJson() != setup_.toJson()) {
            readSetup();
            changed();
        }
    }));
    connections_.push_back(session.document().changed.connect([this](const DocumentChange& c) { songChanged(c); }));
    openLatest();
}

Assistant::~Assistant() {
    stop();                                 // keeps what was said so far
    alive_.reset();
    provider_.reset();
}

void Assistant::readSetup() {
    setup_ = Setup::fromJson(session_.settings().all().value(kSetting, Json::object()));
    dropProvider();
}

// Another setup or another key counts from the next request on.
void Assistant::dropProvider() {
    if (isBusy()) outdated_ = true;
    else provider_.reset();
}

void Assistant::configure(Setup setup) {
    setup_ = std::move(setup);
    dropProvider();
    session_.settings().set(kSetting, setup_.toJson());
    changed();
}

bool Assistant::isReady() const {
    if (options_.makeProvider) return true;
    switch (setup_.service) {
        case Service::claudeCode: return !looked_ || claude_.found();
        case Service::claudeKey: return hasKey(Service::claudeKey);
        case Service::other: return !setup_.otherAddress.empty() && !setup_.otherModel.empty();
        case Service::none: break;
    }
    return false;
}

void Assistant::lookForClaude() {
    if (looking_) return;
    looking_ = true;
    search_.start([this, find = options_.findProgram](const Background& me) {
        const ClaudeProgram found = find ? find([&me] { return me.stopping(); }) : ClaudeProgram();
        me.post([this, found] {
            claude_ = found;
            looking_ = false;
            looked_ = true;
            changed();
        });
    });
    changed();
}

// The key belongs to the address: it must not be sent to another server because somebody changes that.
std::string Assistant::keyName(const Setup& setup, Service service) {
    if (service == Service::other) return "other@" + hostOf(setup.otherAddress);
    return setup.claudeAddress.empty() ? "anthropic" : "anthropic@" + hostOf(setup.claudeAddress);
}

bool Assistant::hasKey(Service service) const {
    const std::string name = keyName(setup_, service);
    if (keys_.count(name) > 0) return true;
    const auto known = keyKnown_.find(name);
    if (known != keyKnown_.end()) return known->second;
    return keyKnown_[name] = options_.secrets->has(name);
}

void Assistant::withKey(const std::string& name, std::function<void(std::optional<std::string>)> then) {
    if (const auto it = keys_.find(name); it != keys_.end()) {
        then(it->second);
        return;
    }
    // The system may ask the user first, which takes as long as it takes. Nobody waits for this thread.
    std::thread([this, name, secrets = options_.secrets, alive = std::weak_ptr<bool>(alive_), then = std::move(then)] {
        const auto key = secrets->get(name);
        juce::MessageManager::callAsync([this, name, key, alive, then] {
            if (alive.expired()) return;
            if (key) keys_[name] = *key;
            then(key);
        });
    }).detach();
}

void Assistant::useKey(Service service, const std::string& key, std::function<void(Result<void>)> done) {
    const std::string clean = trimmed(key), name = keyName(setup_, service);
    const auto store = [this, service, clean, name, done](Result<void> good) {
        if (!good) {
            done(good);
            return;
        }
        keys_[name] = clean;
        keyKnown_[name] = true;
        Setup s = setup_;
        s.service = service;
        configure(std::move(s));
        std::thread([secrets = options_.secrets, name, clean, alive = std::weak_ptr<bool>(alive_), done] {
            const bool stored = secrets->set(name, clean);
            juce::MessageManager::callAsync([alive, done, stored] {
                if (!alive.expired()) done(stored ? Result<void>() : Result<void>(makeError("not_stored", "The system did not store the key. It works until Bitlody is closed.")));
            });
        }).detach();
    };
    if (service == Service::claudeKey) {
        check_ = checkClaudeKey(clean, setup_.claudeAddress, store);
        return;
    }
    check_ = listOpenAiModels(setup_.otherAddress, clean, [store](const Result<std::vector<std::string>>& models) {
        // Not every server can list its models, but every one says so when it does not like the key.
        if (!models && models.error().code != "no_model" && models.error().code != "bad_request") store(models.error());
        else store({});
    });
}

void Assistant::forgetKey(Service service) {
    const std::string name = keyName(setup_, service);
    keys_.erase(name);
    keyKnown_[name] = false;
    options_.secrets->remove(name);
    dropProvider();
    changed();
}

void Assistant::listModels(const std::string& address, const std::string& key, std::function<void(Result<std::vector<std::string>>)> done) {
    if (!key.empty() || hostOf(address) != hostOf(setup_.otherAddress)) {
        check_ = listOpenAiModels(address, key, std::move(done));
        return;
    }
    withKey(keyName(setup_, Service::other), [this, address, done = std::move(done)](const std::optional<std::string>& stored) { check_ = listOpenAiModels(address, stored.value_or(std::string()), done); });
}

void Assistant::withProvider(std::function<void(Result<void>)> then) {
    if (provider_) {
        then({});
        return;
    }
    if (options_.makeProvider) {
        provider_ = options_.makeProvider();
        then(provider_ ? Result<void>() : Result<void>(makeError("no_key", "Nobody is set up to answer.")));
        return;
    }
    // What comes for a turn that is over must not replace the provider of the next one.
    const auto wanted = [this, run = run_] { return run == run_ && isBusy(); };
    if (serving_.service == Service::claudeKey) {
        withKey(keyName(serving_, Service::claudeKey), [this, wanted, then](const std::optional<std::string>& key) {
            if (!wanted()) return;
            if (key) provider_ = std::make_unique<AnthropicProvider>(*key, serving_.claudeAddress);
            then(key ? Result<void>() : Result<void>(makeError("no_key", "There is no key for Claude.")));
        });
    } else if (serving_.service == Service::other && !serving_.otherAddress.empty()) {
        withKey(keyName(serving_, Service::other), [this, wanted, then](const std::optional<std::string>& key) {
            if (!wanted()) return;
            provider_ = std::make_unique<OpenAiProvider>(serving_.otherAddress, key.value_or(std::string()));     // servers on this computer need none
            then({});
        });
    } else if (serving_.service == Service::claudeCode) {
        const auto make = [this, wanted, then] {
            if (!wanted()) return;
            if (!claude_.found()) {
                then(makeError("no_program", "Claude Code was not found on this computer."));
                return;
            }
            const juce::File& settings = session_.options().settingsDir;
            const juce::File folder = settings == juce::File() ? juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("bitlody-assistant") : settings.getChildFile("Assistant");
            provider_ = std::make_unique<ClaudeCodeProvider>(claude_, folder);
            then({});
        };
        if (looked_ && claude_.found()) {
            make();
            return;
        }
        looking_ = true;                    // or the setup page would begin a search of its own, and end this one
        search_.start([this, make, find = options_.findProgram](const Background& me) {
            const ClaudeProgram found = find ? find([&me] { return me.stopping(); }) : ClaudeProgram();
            me.post([this, make, found] {
                claude_ = found;
                looking_ = false;
                looked_ = true;
                changed();
                make();
            });
        });
    } else {
        then(makeError("no_key", "Nobody is set up to answer."));
    }
}

// ------------------------------------------------------------------------------ songs and conversations
// The key is part of the song, so that it stays the same when the file is moved or renamed.
void Assistant::giveSongKey() {
    if (!songKey_.empty()) return;
    const std::string key = randomHex(8);
    const auto r = session_.document().edit(EditInfo("Assistant", Actor::system(), {}, false), [&](Project& p) -> Result<void> {
        Json& view = p.viewState.edit();
        if (!view.is_object()) view = Json::object();
        view[kSetting]["key"] = key;
        return {};
    });
    songKey_ = r ? key : std::string("song");
}

void Assistant::openLatest() {
    songKey_ = keyOf(session_.document().project());
    conversation_ = {};
    agreed_.clear();
    const auto all = conversations();
    if (all.empty()) return;
    if (auto last = store_.load(songKey_, all.front().id)) conversation_ = std::move(*last);
}

Mode Assistant::mode() const { return fromName(kModes, textOf(memberOf(*session_.document().project().viewState, kSetting), "mode"), Mode::direct); }

void Assistant::setMode(Mode mode) {
    if (mode == this->mode()) return;
    const auto r = session_.document().edit(EditInfo("Assistant", Actor::system(), {}, false), [&](Project& p) -> Result<void> {
        Json& view = p.viewState.edit();
        if (!view.is_object()) view = Json::object();
        view[kSetting]["mode"] = kModes[static_cast<std::size_t>(mode)];
        return {};
    });
    juce::ignoreUnused(r);
    changed();
}

void Assistant::songChanged(const DocumentChange& change) {
    if (change.kind != DocumentChange::Kind::load) return;
    // The assistant may have opened the song itself; then the conversation goes on there.
    if (job_ && isBusy())
        for (const auto& step : stepsOf(session_.commands(), job_->call))
            if (step.name == "song_open" || step.name == "song_new") {
                songKey_ = keyOf(session_.document().project());
                return;
            }
    if (isBusy()) stop();                   // is still kept with the song it was about
    openLatest();
    changed();
}

std::vector<ConversationStore::Info> Assistant::conversations() { return songKey_.empty() ? std::vector<ConversationStore::Info>() : store_.list(songKey_); }

void Assistant::startNew() {
    if (isBusy()) stop();
    conversation_ = {};
    agreed_.clear();
    changed();
}

void Assistant::open(const std::string& id) {
    if (id == conversation_.id) return;
    auto found = store_.load(songKey_, id);
    if (!found) return;
    if (isBusy()) stop();
    conversation_ = std::move(*found);
    agreed_.clear();
    changed();
}

void Assistant::remove(const std::string& id) {
    if (id == conversation_.id) startNew();
    store_.remove(songKey_, id);
    changed();
}

void Assistant::restore(Conversation conversation) {
    if (isBusy()) stop();
    giveSongKey();
    store_.save(songKey_, conversation);
    conversation_ = std::move(conversation);
    agreed_.clear();
    changed();
}

void Assistant::save() {
    if (conversation_.empty()) return;
    giveSongKey();
    store_.save(songKey_, conversation_);
}

// -------------------------------------------------------------------------------------------- turns
void Assistant::setPhase(Phase phase, Words status) {
    phase_ = phase;
    status_ = std::move(status);
    changed();
}

Words Assistant::status() const { return status_; }

std::string Assistant::contextFor(const std::vector<Subject>& subjects) {
    std::string text = "<context>\n";
    if (!subjects.empty()) {
        text += "Attached: ";
        for (std::size_t i = 0; i < subjects.size(); ++i) text += (i == 0 ? "" : "; ") + (subjects[i].line.empty() ? subjects[i].id : subjects[i].line);
        text += "\n";
    }
    switch (mode()) {
        case Mode::direct: text += "Edits: made at once.\n"; break;
        case Mode::propose: text += "Edits: become a proposal that the user accepts or rejects.\n"; break;
        case Mode::ask: text += "Edits: the user is asked before each one.\n"; break;
    }
    for (const auto& p : session_.proposals().all())
        if (p->author == actor_ && p->state == Proposal::State::ready) text += "Your proposal " + p->id + " \"" + p->title + "\" still waits for the user. In proposal mode further edits go into it.\n";
    if (!conversation_.entries.empty() && conversation_.entries.back().code == "stopped") text += "The user has stopped your last answer.\n";
    text += std::string("Interface language: ") + (session_.language() == "zh-Hant" ? "Traditional Chinese (Taiwan)" : session_.chinese() ? "Simplified Chinese" : "English") + "\n</context>\n\n";
    return text;
}

void Assistant::addRequest(const std::string& text, const std::vector<Subject>& subjects) {
    const std::string full = contextFor(subjects) + text;
    Entry entry;
    entry.kind = Entry::Kind::user;
    entry.text = text;
    entry.subjects = subjects;
    entry.waiting = isBusy();
    conversation_.entries.push_back(std::move(entry));
    if (isBusy()) queued_.push_back(full);
    else conversation_.messages.push_back(textMessage("user", full));
}

void Assistant::send(const std::string& text, std::vector<Subject> subjects) {
    const std::string clean = trimmed(text);
    if (clean.empty()) return;
    if (conversation_.id.empty()) {
        conversation_.id = randomHex(8);
        conversation_.title = firstLine(clean, 80);
    }
    giveSongKey();                          // now, because the song may be closed before the answer has come
    conversation_.time = nowSeconds();
    if (isBusy()) {
        addRequest(clean, subjects);
        changed();
        return;
    }
    messagesBefore_ = conversation_.messages.size();
    const std::size_t first = conversation_.entries.size();
    addRequest(clean, subjects);
    beginTurn(first);
    request();
}

void Assistant::beginTurn(std::size_t firstEntry) {
    ++run_;
    serving_ = setup_;
    if (std::exchange(outdated_, false)) provider_.reset();
    requests_ = 0;
    thought_.clear();
    queued_.clear();
    calls_.clear();
    results_ = Json::array();
    jobs_.clear();
    job_.reset();
    Turn turn;
    turn.time = nowSeconds();
    turn.first = firstEntry;
    turn.running = true;
    turn.model = serving_.model();
    conversation_.turns.push_back(std::move(turn));
    setPhase(Phase::thinking, {"Thinking", "正在思考"});
}

void Assistant::retry() {
    if (isBusy() || conversation_.messages.empty() || conversation_.entries.empty()) return;
    Entry& last = conversation_.entries.back();
    if (last.kind != Entry::Kind::notice || !last.canRetry) return;
    last.canRetry = false;
    if (textOf(conversation_.messages.back(), "role") == "assistant") conversation_.messages.push_back(textMessage("user", "Go on where you stopped."));
    messagesBefore_ = conversation_.messages.size() - 1;
    beginTurn(conversation_.entries.size());
    request();
}

void Assistant::request() {
    if (++requests_ > kMostRequests) {
        notice("many_steps", {}, true);
        finishTurn();
        return;
    }
    setPhase(Phase::thinking, {"Thinking", "正在思考"});
    replyEntries_ = conversation_.entries.size();
    newParagraph_ = true;
    withProvider([this, run = run_](Result<void> ready) {
        if (run != run_ || !isBusy()) return;
        if (!ready) {
            failed(ready.error());
            return;
        }
        ModelRequest r;
        r.model = serving_.model();
        r.effort = serving_.service == Service::other ? std::string() : serving_.effort;
        r.system = system_;
        r.tools = tools_;
        r.messages = conversation_.messages;
        if (provider_->isAgent()) {
            r.session = conversation_.session;
            r.heard = conversation_.session.empty() ? 0 : conversation_.told;
            r.runTool = [this](ToolCall call, ToolDone done) { addJob(std::move(call), std::move(done)); };
        }

        ModelEvents e;
        e.onText = [this](const std::string& more) {
            if (newParagraph_ && trimmed(more).empty()) return;
            if (std::exchange(newParagraph_, false)) replyEntry_ = addEntry({});
            conversation_.entries[replyEntry_].text += more;
            if (phase_ != Phase::acting && phase_ != Phase::asking) setPhase(Phase::writing, {"Answering", "正在回答"});
            else changed();
        };
        e.onTextEnds = [this] { newParagraph_ = true; };
        e.onThought = [this](const std::string& more) {
            static constexpr std::size_t kMost = 600;
            thought_ += more;
            if (thought_.size() > 2 * kMost) {
                std::size_t from = thought_.size() - kMost;
                while (from < thought_.size() && (static_cast<unsigned char>(thought_[from]) & 0xC0u) == 0x80u) ++from;
                thought_.erase(0, from);
            }
            if (phase_ == Phase::writing || phase_ == Phase::retrying) setPhase(Phase::thinking, {"Thinking", "正在思考"});
            else changed();
        };
        e.onCall = [this](const std::string& tool) {
            newParagraph_ = true;
            const Command* c = session_.commands().find(tool);
            if (phase_ != Phase::acting && phase_ != Phase::asking) setPhase(Phase::preparing, {"Preparing: " + (c ? c->title : tool), "正在准备：" + (c ? c->titleZh : tool)});
        };
        e.onRetry = [this](double seconds, const Error& error) {
            // What has come so far will be said again.
            auto& entries = conversation_.entries;
            std::size_t i = replyEntries_;
            while (i < entries.size()) {
                if (entries[i].kind == Entry::Kind::reply && !(provider_ && provider_->isAgent())) entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(i));
                else ++i;
            }
            newParagraph_ = true;
            const std::string wait = std::to_string(std::max(1, static_cast<int>(std::ceil(seconds))));
            const bool offline = error.code == "offline";
            setPhase(Phase::retrying, {(offline ? "No connection, trying again in " : "The server is busy, trying again in ") + wait + " s", (offline ? "连接中断，" : "服务器繁忙，") + wait + " 秒后重试"});
        };
        e.onDone = [this](Result<ModelReply> result) {
            if (result) replied(std::move(*result));
            else failed(result.error());
        };
        provider_->start(std::move(r), std::move(e));
    });
}

void Assistant::replied(ModelReply reply) {
    Turn& turn = conversation_.turns.back();
    turn.usage += reply.usage;
    if (!reply.model.empty()) turn.model = reply.model;
    const std::optional<double> cost = reply.dollars >= 0.0 ? std::optional<double>(reply.dollars) : costOf(reply.model, reply.usage);
    turn.dollars += cost.value_or(0.0);
    turn.priced = cost.has_value();
    turn.included = reply.included;
    if (reply.thinkingRejected) removeThinking(conversation_.messages);

    using Stop = ModelReply::Stop;
    if (reply.stop == Stop::refused) {
        // The request is taken out again, or the model would decline everything that follows, too.
        while (conversation_.messages.size() > messagesBefore_) conversation_.messages.erase(conversation_.messages.size() - 1);
        notice("refused", reply.why, false);
        finishTurn();
        return;
    }
    const bool agent = provider_ && provider_->isAgent();
    if (agent && reply.content.empty()) reply.content.push_back({{"type", "text"}, {"text", "(Done.)"}});
    if (reply.stop != Stop::tools) {        // a call that was cut off is not run, so it must not be in the history either
        Json kept = Json::array();
        for (auto& block : reply.content)
            if (textOf(block, "type") != "tool_use") kept.push_back(std::move(block));
        reply.content = std::move(kept);
    }
    if (!reply.content.empty()) conversation_.messages.push_back({{"role", "assistant"}, {"content", reply.content}});
    if (agent) {
        conversation_.session = reply.session;
        conversation_.told = conversation_.messages.size();
    }

    if (reply.stop == Stop::tools) {
        runTools(callsIn(reply.content));
        return;
    }
    if (reply.stop == Stop::paused) {
        request();
        return;
    }
    if (reply.stop == Stop::length) notice("cut_off", {}, true);
    if (reply.stop == Stop::full) notice("full", {}, false);
    finishTurn();
}

void Assistant::failed(const Error& error) {
    if (error.code == "bad_key") {          // it was good once, so it has been revoked or replaced
        keys_.erase(keyName(serving_, serving_.service));
        provider_.reset();
    }
    if (error.code == "no_program") {
        provider_.reset();
        looked_ = false;
    }
    notice(error.code, error.message, true);
    finishTurn();
}

void Assistant::notice(const std::string& code, const std::string& text, bool canRetry) {
    Entry e;
    e.kind = Entry::Kind::notice;
    e.code = code;
    e.text = text;
    e.canRetry = canRetry;
    addEntry(std::move(e));
}

std::size_t Assistant::addEntry(Entry entry) {
    auto& all = conversation_.entries;
    std::size_t place = all.size();
    while (place > 0 && all[place - 1].waiting) --place;
    all.insert(all.begin() + static_cast<std::ptrdiff_t>(place), std::move(entry));
    return place;
}

void Assistant::finishTurn() {
    Turn& turn = conversation_.turns.back();
    if (!turn.step.empty()) juce::ignoreUnused(runQuietly("history", {{"action", "end"}}));
    if (const Proposal* open = openProposal()) {
        turn.proposal = open->id;
        if (!runQuietly("proposal", {{"action", "submit"}})) {      // nothing in it
            juce::ignoreUnused(runQuietly("proposal", {{"action", "withdraw"}}));
            turn.proposal.clear();
        }
    }
    turn.running = false;
    for (auto& e : conversation_.entries) e.running = false;
    question_.reset();
    delay_.reset();
    jobs_.clear();
    job_.reset();
    control_.reset();
    calls_.clear();
    results_ = Json::array();
    thought_.clear();
    ++run_;
    conversation_.time = nowSeconds();
    phase_ = Phase::idle;
    status_ = {};
    save();

    // What the user has written meanwhile is the next request.
    if (!queued_.empty()) {
        messagesBefore_ = conversation_.messages.size();
        std::size_t first = conversation_.entries.size();
        for (std::size_t i = conversation_.entries.size(); i-- > 0;)
            if (std::exchange(conversation_.entries[i].waiting, false)) first = i;
        std::string text;
        for (const auto& q : queued_) text += (text.empty() ? "" : "\n\n") + q;
        conversation_.messages.push_back(textMessage("user", text));
        beginTurn(first);
        request();
        return;
    }
    changed();
}

void Assistant::stop() {
    if (!isBusy()) return;
    ++run_;
    if (provider_) provider_->stop();
    if (control_) control_->cancelled = true;
    // Everything that was called needs an answer, also what will not run any more.
    if (!calls_.empty()) {
        Json content = std::exchange(results_, Json::array());
        for (std::size_t i = content.size(); i < calls_.size(); ++i) content.push_back(resultBlock(calls_[i].id, ToolAnswer::of("The user has stopped this before it was finished.", true)));
        conversation_.messages.push_back({{"role", "user"}, {"content", std::move(content)}});
    } else {
        std::string said;
        for (std::size_t i = std::min(replyEntries_, conversation_.entries.size()); i < conversation_.entries.size(); ++i)
            if (conversation_.entries[i].kind == Entry::Kind::reply) said += (said.empty() ? "" : "\n\n") + conversation_.entries[i].text;
        if (!trimmed(said).empty() && textOf(conversation_.messages.back(), "role") == "user") conversation_.messages.push_back(textMessage("assistant", said));
    }
    const std::vector<std::string> unread = std::exchange(queued_, {});
    for (auto& e : conversation_.entries) e.waiting = false;
    for (const auto& text : unread) conversation_.messages.push_back(textMessage("user", text));
    notice("stopped", {}, false);
    finishTurn();
}

bool Assistant::canRevert(const Turn& turn) const { return !turn.running && !turn.step.empty() && turn.edits > 0 && !turn.reverted; }

void Assistant::revert(std::size_t index) {
    if (index >= conversation_.turns.size() || !canRevert(conversation_.turns[index])) return;
    if (session_.run("history", {{"action", "revert"}, {"id", conversation_.turns[index].step}})) conversation_.turns[index].reverted = true;
    changed();
}

// -------------------------------------------------------------------------------------------- tools
CommandResult Assistant::runQuietly(const std::string& command, Json params) {
    CommandContext context{session_, session_.document(), actor_};
    return session_.commands().executeNow(context, command, std::move(params));
}

const Proposal* Assistant::openProposal() const {
    for (const auto& p : session_.proposals().all())
        if (p->author == actor_ && p->state == Proposal::State::drafting) return p.get();
    return nullptr;
}

void Assistant::openProposalForTurn() {
    // One that still waits for the user is worked on further, so that "a bit softer" does not start from the song again.
    for (const auto& p : session_.proposals().all())
        if (p->author == actor_ && p->state == Proposal::State::ready && runQuietly("proposal", {{"action", "reopen"}, {"id", p->id}})) return;
    const Turn& turn = conversation_.turns.back();
    std::string title;
    for (std::size_t i = turn.first; i < conversation_.entries.size() && title.empty(); ++i)
        if (conversation_.entries[i].kind == Entry::Kind::user) title = firstLine(conversation_.entries[i].text, 72);
    juce::ignoreUnused(runQuietly("proposal", {{"action", "begin"}, {"title", title.empty() ? conversation_.title : title}}));
}

void Assistant::runTools(std::vector<ToolCall> calls) {
    if (calls.empty()) {                    // it said so, but there is none
        finishTurn();
        return;
    }
    calls_ = std::move(calls);
    results_ = Json::array();
    const auto wanted = calls_;             // the list may be gone before the last one has started
    for (const auto& call : wanted)
        addJob(call, [this, id = call.id](const ToolAnswer& answer) {
            results_.push_back(resultBlock(id, answer));
            if (results_.size() == calls_.size()) answered(std::exchange(results_, Json::array()));
        });
}

void Assistant::answered(Json results) {
    calls_.clear();
    for (const auto& text : queued_) results.push_back({{"type", "text"}, {"text", text}});
    queued_.clear();
    for (auto& e : conversation_.entries) e.waiting = false;
    conversation_.messages.push_back({{"role", "user"}, {"content", std::move(results)}});
    request();
}

void Assistant::addJob(ToolCall call, ToolDone done) {
    Job job;
    job.call = std::move(call);
    job.done = std::move(done);
    jobs_.push_back(std::move(job));
    nextJob();
}

void Assistant::nextJob() {
    if (job_ || jobs_.empty()) return;
    job_ = std::move(jobs_.front());
    jobs_.pop_front();
    checkJob();
}

// Decides what has to happen before the call runs. Called again after every answer of the user.
void Assistant::checkJob() {
    Job& job = *job_;
    if (!isBusy()) {
        finishJob(ToolAnswer::of("The user has stopped this. Nothing was changed.", true));
        return;
    }
    if (!job.call.unreadable.empty()) {
        finishJob(ToolAnswer::of(dump(Json{{"INVALID_JSON", shortened(job.call.unreadable, 2000)}}) + "\nThis is not valid JSON, so nothing was changed. Send the call again.", true));
        return;
    }
    if (job.call.name == "history" && (textOf(job.call.input, "action") == "begin" || textOf(job.call.input, "action") == "end")) {
        finishJob(ToolAnswer::of("Not needed: everything you do for this request is one undo step."));
        return;
    }
    const auto steps = stepsOf(session_.commands(), job.call);
    const auto any = [&](CommandKind kind) { return std::any_of(steps.begin(), steps.end(), [&](const Step& s) { return s.command && s.command->kind == kind; }); };
    const bool edits = any(CommandKind::edit), files = any(CommandKind::file);
    const Mode how = mode();
    if (edits && how == Mode::propose && !openProposal()) openProposalForTurn();

    const bool onSong = !openProposal();
    for (const auto& step : steps) {
        // Edits of a proposal can do no harm; the user decides about them later.
        if (!onSong && step.command && step.command->kind == CommandKind::edit) continue;
        const Danger danger = dangerOf(step, session_.document().project(), session_.document().isModified());
        if (!danger.any()) continue;
        job.consent = true;                 // it runs only after the user has agreed
        if (agreed_.count(danger.key) > 0 || job.allowed.count(danger.key) > 0) continue;
        Question q{danger.title, danger.detail};
        q.danger = danger.key != "accept";
        ask(std::move(q), danger.key);
        return;
    }
    if (how == Mode::ask && (edits || files) && agreed_.count("edits") == 0 && job.allowed.empty()) {
        const Words what = steps.size() == 1 ? describe(steps.front(), session_.document().project()) : Words{std::to_string(steps.size()) + " edits", std::to_string(steps.size()) + " 项修改"};
        ask({what, {"The AI would like to do this now.", "AI 想现在执行这一步。"}}, "edits");
        return;
    }
    if (edits && onSong) waitForUser();
    else runJob();
}

void Assistant::ask(Question question, std::string key) {
    question_ = std::move(question);
    questionKey_ = std::move(key);
    setPhase(Phase::asking, {"Waiting for your answer", "等你决定"});
}

void Assistant::answer(Consent consent) {
    if (!question_ || !job_) return;
    question_.reset();
    if (consent == Consent::no) {
        finishJob(ToolAnswer::of("The user has said no to this. Nothing was changed. Do not try it in another way; ask what they would like instead.", true));
        return;
    }
    if (consent == Consent::always) agreed_.insert(questionKey_);
    job_->allowed.insert(questionKey_);
    job_->consent = true;
    phase_ = Phase::acting;
    checkJob();
}

// The song must not change under the hand of somebody who is dragging something.
void Assistant::waitForUser() {
    static constexpr double kPatience = 2.0;
    static constexpr int kPause = 40;
    if (!userIsBusy || !userIsBusy()) {
        runJob();
        return;
    }
    const double now = juce::Time::getMillisecondCounterHiRes() / 1000.0;
    if (job_->since <= 0.0) job_->since = now;
    if (now - job_->since > kPatience) {
        finishJob(ToolAnswer::of("The user is moving something with the mouse right now, so nothing was changed. Try again in a moment.", true));
        return;
    }
    delay_ = std::make_unique<Delay>(kPause, [this] { waitForUser(); });
}

void Assistant::runJob() {
    Job& job = *job_;
    ++job.rounds;
    const auto steps = stepsOf(session_.commands(), job.call);
    const bool edits = std::any_of(steps.begin(), steps.end(), [](const Step& s) { return s.command && s.command->kind == CommandKind::edit; });
    Turn& turn = conversation_.turns.back();
    const Proposal* proposal = openProposal();
    if (edits && !proposal && turn.step.empty()) {
        std::string label;
        for (std::size_t i = turn.first; i < conversation_.entries.size() && label.empty(); ++i)
            if (conversation_.entries[i].kind == Entry::Kind::user) label = firstLine(conversation_.entries[i].text, 60);
        if (const auto begun = runQuietly("history", {{"action", "begin"}, {"name", label.empty() ? conversation_.title : label}})) turn.step = textOf(begun->data, "turn");
    }

    const Words title = steps.size() == 1 ? describe(steps.front(), session_.document().project()) : Words{std::to_string(steps.size()) + " commands", std::to_string(steps.size()) + " 条命令"};
    if (job.rounds == 1) {
        Entry e;
        e.kind = Entry::Kind::action;
        e.command = steps.size() == 1 ? steps.front().name : job.call.name;
        e.title = title;
        e.running = true;
        job.entry = addEntry(std::move(e));
        newParagraph_ = true;
    }
    setPhase(Phase::acting, title);

    control_ = std::make_shared<CallControl>();
    const auto control = control_;
    const std::weak_ptr<bool> alive = alive_;
    const auto previous = std::exchange(bitlody::detail::currentCallSlot, control);
    const auto done = [this, alive, run = run_, edits](CommandResult result) {
        if (alive.lock() && run == run_ && job_) jobDone(std::move(result), edits);
    };
    // The user has just been asked about this one. It is their decision, also where AIs may only make proposals.
    if (steps.size() == 1 && steps.front().name == "proposal_accept") session_.runAs(Actor::user(), {}, steps.front().name, steps.front().params, done);
    else runForAi(session_, actor_, job.call.name, job.call.input, done);
    bitlody::detail::currentCallSlot = previous;
}

void Assistant::jobDone(CommandResult result, bool edits) {
    Entry& shown = conversation_.entries[job_->entry];
    shown.activity = control_ ? control_->activity.load() : 0;
    static constexpr int kMostRounds = 12;
    if (!result && result.error().code == "needs_ok") {
        repeated_.insert(shown.activity);
        if (!job_->consent) {
            const std::string what = firstLine(result.error().message, 200);
            Question q{{"Go ahead?", "要继续吗？"}, {what, "这一步会删除或替换你自己做的内容。"}};
            q.danger = true;
            q.canAlways = false;
            ask(std::move(q), "go_ahead");
            return;
        }
        if (!std::exchange(job_->separated, true)) separateRemovals(job_->call, session_.document().project());
        if (addConfirmation(job_->call, result.error()) && job_->rounds < kMostRounds) {
            runJob();
            return;
        }
    }
    shown.running = false;
    shown.ok = result.ok();
    if (result && edits) ++conversation_.turns.back().edits;
    finishJob(toolAnswer(result, edits));
}

void Assistant::finishJob(ToolAnswer answer) {
    question_.reset();
    delay_.reset();
    control_.reset();
    const ToolDone done = std::move(job_->done);
    job_.reset();
    const std::uint64_t run = run_;
    if (isBusy() && jobs_.empty()) setPhase(Phase::thinking, {"Thinking", "正在思考"});
    if (done) done(std::move(answer));
    if (run == run_) nextJob();
}

}  // namespace bitlody::assistant
