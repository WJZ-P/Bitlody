#pragma once
// A session without window, sound card and server, and shorthands to run commands the way an AI or the
// user does.
//
//     Rig rig;
//     rig.ok("track_edit", {{"ops", {{{"op", "add"}, {"name", "Bass"}}}}});       // fails the test on an error
//     CHECK(rig.text.find("t2 Bass") != std::string::npos);
//     CHECK(rig.fails("track_mute", {{"track", "Base"}}).message.find("Bass") != std::string::npos);
#include "api/Session.h"
#include "core/Diff.h"
#include "core/Music.h"

#include <juce_events/juce_events.h>

#include <catch_amalgamated.hpp>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::testing {

class Rig {
public:
    explicit Rig(SessionOptions options = quiet()) : session(std::move(options)) { registerSongCommands(session.commands()); }

    static SessionOptions quiet() {
        SessionOptions o;
        o.openAudioDevice = false;
        o.startServer = false;
        return o;
    }

    // ---- As an AI. The result of the last call stays in `text`, `data`, `warnings` and `images`.
    Json ok(const std::string& command, Json params = Json::object()) { return good(command, params, call(command, params, Actor::ai("Tester"))); }
    Error fails(const std::string& command, Json params = Json::object()) { return bad(command, params, Actor::ai("Tester")); }

    // ---- As the user: a missing target means the selection.
    Json click(const std::string& command, Json params = Json::object()) { return good(command, params, call(command, params, Actor::user())); }
    Error clickFails(const std::string& command, Json params = Json::object()) { return bad(command, params, Actor::user()); }

    // Runs a command and waits for it, however long it takes.
    CommandResult call(const std::string& command, Json params, const Actor& actor) {
        CommandContext context{session, branch ? *branch : session.document(), actor};
        const auto result = std::make_shared<std::optional<CommandResult>>();
        session.commands().execute(context, command, std::move(params), [result](CommandResult r) { *result = std::move(r); });
        for (int i = 0; i < 6000 && !*result; ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil(10);
        if (!*result) return makeError("timeout", command + " never answered");
        return std::move(**result);
    }

    // ---- The song
    const Project& song() { return (branch ? *branch : session.document()).project(); }
    std::uint64_t revision() { return (branch ? *branch : session.document()).revision(); }
    const Track& track(const std::string& name) {
        for (const auto& t : song().tracks)
            if (t->name == name || t->id.str() == name) return *t;
        if (name == "master") return *song().master;
        FAIL("there is no track " << name);
        return *song().master;
    }
    const Clip& clip(const std::string& id) {
        const Clip* c = song().findClip(ClipId::parse(id).value_or(ClipId{}));
        if (!c) FAIL("there is no clip " << id);
        return *c;
    }
    int steps() { return static_cast<int>(session.document().historyPosition()); }

    juce::ScopedJuceInitialiser_GUI init;
    Session session;
    Document* branch = nullptr;             // calls go to this copy of the song, as during a proposal
    std::string text;
    Json data;
    std::vector<std::string> warnings;
    std::vector<CommandImage> images;

    bool says(const std::string& part) const { return text.find(part) != std::string::npos; }
    bool warns(const std::string& part) const {
        for (const auto& w : warnings)
            if (w.find(part) != std::string::npos) return true;
        return false;
    }

private:
    Json good(const std::string& command, const Json& params, CommandResult r) {
        INFO(command << " " << params.dump());
        if (!r) FAIL(r.error().code << ": " << r.error().message << " / " << r.error().hint);
        text = r->text;
        data = r->data;
        warnings = r->warnings;
        images = r->images;
        CHECK_FALSE(session.document().inGroup());
        CHECK(warnings.size() <= 5);
        return data;
    }
    Error bad(const std::string& command, const Json& params, const Actor& actor) {
        INFO(command << " " << params.dump());
        const ProjectPtr before = (branch ? *branch : session.document()).snapshot();
        const auto stepsBefore = steps();
        auto r = call(command, params, actor);
        if (r) FAIL("should have failed, but said: " << r->text << r->data.dump());
        CHECK_FALSE(session.document().inGroup());
        CHECK(diffProjects(*before, song()).empty());
        CHECK(steps() == stepsBefore);
        CHECK_FALSE(r.error().message.empty());
        return r.error();
    }
};

inline bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

}  // namespace bitlody::testing
