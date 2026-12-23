// What a new session takes over from the settings of the last one.
#include "api/ApiServer.h"
#include "api/Session.h"

#include <juce_events/juce_events.h>

#include <catch_amalgamated.hpp>

#include <memory>

using namespace bitlody;

TEST_CASE("the connection for other programs stays off when the user has switched it off") {
    const juce::ScopedJuceInitialiser_GUI init;
    const juce::File folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("bitlody-boot-test-" + juce::Uuid().toString());
    REQUIRE(folder.createDirectory().wasOk());
    const auto options = [&] {
        SessionOptions o;
        o.settingsDir = folder;
        o.openAudioDevice = false;
        o.port = 18739;                                 // not that of a Bitlody that runs right now
        return o;
    };
    {
        const auto session = createSession(options());
        CHECK(session->server() != nullptr);
        session->settings().set("server.enabled", false);
    }
    {
        const auto session = createSession(options());
        CHECK(session->server() == nullptr);
        session->settings().set("server.enabled", true);
    }
    CHECK(createSession(options())->server() != nullptr);
    folder.deleteRecursively();
}
