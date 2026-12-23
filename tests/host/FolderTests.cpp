// Walking through folders without going in circles.
#include "Support.h"
#include "host/Folders.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace bitlody;
using namespace bitlody::host;
using namespace bitlody::testing;

TEST_CASE("files are found in all folders, but not in circles", "[folders]") {
    TempFolder temp;
    const auto root = temp.path.getChildFile("samples"), other = temp.path.getChildFile("other disk");
    for (const char* name : {"kick.wav", "notes.txt", "Drums/snare.WAV", "Drums/Deep/hat.flac", ".hidden/secret.wav"}) REQUIRE(root.getChildFile(name).create());
    REQUIRE(other.getChildFile("voice.wav").create());
    const auto found = [&] {
        std::vector<std::string> out;
        forEachFile(root, "*.wav;*.flac", [&](const juce::File& f) { out.push_back(f.getFileName().toStdString()); return true; });
        std::sort(out.begin(), out.end());
        return out;
    };
    // On Windows a name with a dot is as visible as any other.
    const auto withDot = [](std::vector<std::string> names) {
#ifdef _WIN32
        names.insert(names.begin() + 2, "secret.wav");
#endif
        return names;
    };
    CHECK(found() == withDot({"hat.flac", "kick.wav", "snare.WAV"}));
    CHECK_FALSE(leadsInCircles(root.getChildFile("Drums")));

    const auto back = root.getChildFile("Drums/Deep/back"), up = root.getChildFile("up"), aside = root.getChildFile("aside");
    if (!root.createSymbolicLink(back, false)) SKIP("links need special rights here");
    REQUIRE(temp.path.createSymbolicLink(up, false));
    REQUIRE(other.createSymbolicLink(aside, false));
    REQUIRE(root.createSymbolicLink(other.getChildFile("and back"), false));       // samples -> other disk -> samples
    CHECK(leadsInCircles(back));
    CHECK(leadsInCircles(up));
    CHECK_FALSE(leadsInCircles(aside));
    CHECK(leadsInCircles(aside.getChildFile("and back")));
    CHECK(found() == withDot({"hat.flac", "kick.wav", "snare.WAV", "voice.wav"}));

    int seen = 0;
    forEachFile(root, "*.wav", [&](const juce::File&) { return ++seen < 2; });
    CHECK(seen == 2);
    forEachFile(root.getChildFile("nowhere"), "*", [&](const juce::File&) { FAIL("a folder that is not there"); return true; });
}
