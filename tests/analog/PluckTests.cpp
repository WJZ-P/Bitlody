// "pluck": strings that are in tune, fade as long as they should and change with the way they are picked.
#include "Measure.h"
#include "Rig.h"

#include <catch_amalgamated.hpp>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

using Settings = std::vector<std::pair<std::string, double>>;

// The string alone: no body, no scratching, no stretching. `changes` come on top.
struct Bare : Rig {
    explicit Bare(const Settings& changes = {}, double sampleRate = 48000.0) : Rig("pluck", nullptr, sampleRate) {
        for (const auto& [id, value] : Settings{{"noise", 0}, {"tension", 0}, {"body", 0}, {"decay_key", 0}, {"spread", 0}, {"velocity", 0}, {"wheel_vibrato", 0}}) set(id, value);
        for (const auto& [id, value] : changes) set(id, value);
    }
};
Audio string(const Settings& changes, int pitch, double seconds, int velocity = 100) {
    Bare rig(changes);
    rig.on(0.0, pitch, velocity);
    return rig.render(seconds);
}
double partial(const Audio& a, double hz, double from, double seconds) { return amplitudeAt(a.mono(), a.sampleRate, hz, from, seconds); }

}  // namespace

// ----------------------------------------------------------------------------------------- the string
TEST_CASE("pluck: every kind of string is in tune over the keyboard") {
    const std::vector<Settings> kinds = {{}, {{"damping", 0}}, {{"damping", 100}}, {{"stiffness", 40}}, {{"stiffness", 100}}, {{"buzz", 100}}, {{"noise", 100}}, {{"position", 50}, {"pickup", 13}}, {{"hardness", 100}, {"position", 2}}};
    for (const Settings& kind : kinds)
        for (int pitch = 24; pitch <= 108; pitch += 7) {
            INFO((kind.empty() ? "plain" : kind.front().first + " " + std::to_string(kind.front().second)) << ", pitch " << pitch);
            Settings s = {{"decay", 20000}};
            s.insert(s.end(), kind.begin(), kind.end());
            const double hz = noteHz(pitch), window = pitch < 36 ? 0.5 : 0.25;
            CHECK(std::abs(centsBetween(frequencyNear(string(s, pitch, 0.1 + 1.6 * window).mono(), 48000, hz, 0.05, window), hz)) < 3.0);
        }
}

TEST_CASE("pluck: fades by 60 dB in the time that is set") {
    const auto fall = [](const Settings& s, int pitch, double from, double to) {
        const Audio a = string(s, pitch, to + 0.3);
        return toDb(partial(a, noteHz(pitch), to, 0.15) / partial(a, noteHz(pitch), from, 0.15));
    };
    CHECK(fall({{"decay", 2000}}, 60, 0.2, 1.2) == Catch::Approx(-30.0).margin(0.5));
    CHECK(fall({{"decay", 8000}}, 60, 0.2, 1.2) == Catch::Approx(-7.5).margin(0.3));
    CHECK(fall({{"decay", 2000}}, 84, 0.2, 0.7) == Catch::Approx(-15.0).margin(0.5));
    // With key tracking an octave up fades twice as fast, an octave down half as fast.
    CHECK(fall({{"decay", 2000}, {"decay_key", 100}}, 72, 0.2, 0.7) == Catch::Approx(-30.0).margin(0.5));
    CHECK(fall({{"decay", 2000}, {"decay_key", 100}}, 48, 0.2, 1.2) == Catch::Approx(-15.0).margin(0.5));
}

TEST_CASE("pluck: a released string is damped within the release time") {
    const auto left = [](double release) {
        Bare rig({{"decay", 20000}, {"release", release}});
        rig.note(0.0, 0.5, 57);
        const Audio a = rig.render(1.2);
        return toDb(a.rms(0.5 + 0.3, 0.5 + 0.35) / a.rms(0.45, 0.5));
    };
    CHECK(left(300) < -50.0);
    CHECK(left(300) > -75.0);
    CHECK(left(3000) == Catch::Approx(-6.0).margin(1.5));
    CHECK(left(20000) > -3.0);
}

TEST_CASE("pluck: the palm shortens and darkens notes, soft ones only if that is wanted") {
    const auto sound = [](const Settings& s, int velocity) {
        const Audio a = string(s, 48, 1.0, velocity);
        return std::pair(toDb(a.rms(0.4, 0.5) / a.rms(0.0, 0.05)), centroid(a.mono(), 48000, 0.0, 8192));
    };
    const auto open = sound({}, 110), muted = sound({{"mute", 100}}, 110);
    CHECK(muted.first < open.first - 40.0);
    CHECK(muted.second < 0.7 * open.second);
    CHECK(sound({{"mute_velocity", 100}}, 110).first == Catch::Approx(open.first).margin(1.0));
    CHECK(sound({{"mute_velocity", 100}}, 30).first < open.first - 40.0);
}

TEST_CASE("pluck: high partials fade faster with damping") {
    const auto fall = [](double damping) {
        const Audio a = string({{"damping", damping}, {"decay", 10000}}, 45, 1.2);
        return toDb(partial(a, 12 * noteHz(45), 0.8, 0.2) / partial(a, 12 * noteHz(45), 0.1, 0.2));
    };
    CHECK(fall(0) > -8.0);
    CHECK(fall(40) < fall(0) - 3.0);
    CHECK(fall(70) < -30.0);
}

TEST_CASE("pluck: stiffness stretches the overtones") {
    const auto overtone = [](double stiffness) {
        const auto mono = string({{"stiffness", stiffness}, {"decay", 20000}, {"damping", 0}}, 45, 1.0).mono();
        const auto m = spectrum(mono, 4800, 32768);
        // The loudest partial around the sixth harmonic.
        const double hz = noteHz(45), bin = 48000.0 / 32768.0;
        std::size_t best = static_cast<std::size_t>(5.6 * hz / bin);
        for (std::size_t i = best; i < static_cast<std::size_t>(6.55 * hz / bin); ++i)
            if (m[i] > m[best]) best = i;
        return static_cast<double>(best) * bin / hz;
    };
    CHECK(overtone(0) == Catch::Approx(6.0).margin(0.01));
    CHECK(overtone(50) > 6.02);
    CHECK(overtone(50) < 6.5);
}

TEST_CASE("pluck: a hard stroke on a loose string begins sharp") {
    const auto mono = string({{"tension", 100}, {"decay", 20000}}, 57, 1.0, 127).mono();
    CHECK(centsBetween(frequencyNear(mono, 48000, noteHz(57), 0.0, 0.04), noteHz(57)) > 15.0);
    CHECK(centsBetween(frequencyNear(mono, 48000, noteHz(57), 0.0, 0.04), noteHz(57)) < 65.0);
    CHECK(centsBetween(frequencyNear(mono, 48000, noteHz(57), 0.6, 0.2), noteHz(57)) == Catch::Approx(0.0).margin(0.5));
}

TEST_CASE("pluck: a rattling string never gets louder") {
    for (const int pitch : {28, 40, 52, 64, 76, 88}) {
        INFO("pitch " << pitch);
        const Audio a = string({{"buzz", 100}, {"decay", 30000}, {"damping", 0}}, pitch, 4.0, 127);
        double last = a.rms(0.0, 0.5);
        for (double at = 0.5; at < 3.9; at += 0.5) {
            const double now = a.rms(at, at + 0.5);
            CHECK(now < 1.02 * last);
            last = now;
        }
        CHECK(last > 0.05 * a.rms(0.0, 0.5));
    }
}

TEST_CASE("pluck: pairs of strings beat or sound in octaves") {
    const double hz = noteHz(69);
    const Audio pair = string({{"strings", 1}, {"detune", 30}, {"decay", 20000}}, 69, 1.4);
    const double flat = partial(pair, hz * std::exp2(-15.0 / 1200.0), 0.05, 1.2), sharp = partial(pair, hz * std::exp2(15.0 / 1200.0), 0.05, 1.2);
    CHECK(flat == Catch::Approx(sharp).epsilon(0.3));
    CHECK(partial(pair, hz, 0.05, 1.2) < 0.1 * flat);

    const Audio single = string({{"decay", 20000}}, 69, 0.8), octave = string({{"strings", 2}, {"detune", 0}, {"decay", 20000}}, 69, 0.8);
    const auto second = [&](const Audio& a) { return partial(a, 2 * hz, 0.05, 0.6) / partial(a, hz, 0.05, 0.6); };
    CHECK(second(octave) > 1.8 * second(single));
}

// ------------------------------------------------------------------------------------------- the pick
TEST_CASE("pluck: position and pickup take away the partials that have a node there") {
    const double hz = noteHz(45);
    const auto ratio = [&](const Settings& s, int harmonic) {
        const Audio a = string(s, 45, 0.6);
        return partial(a, harmonic * hz, 0.05, 0.4) / partial(a, hz, 0.05, 0.4);
    };
    CHECK(ratio({{"position", 50}}, 2) < 0.35 * ratio({{"position", 25}}, 2));        // no stroke hits the middle exactly
    CHECK(ratio({{"position", 10}, {"pickup", 25}}, 4) < 0.05 * ratio({{"position", 10}}, 4));
    CHECK(ratio({{"position", 10}, {"pickup", 50}}, 2) < 0.05 * ratio({{"position", 10}}, 2));
}

TEST_CASE("pluck: a harder pick sounds brighter, and so does a harder stroke") {
    const auto brightness = [](const Settings& s, int velocity) { return centroid(string(s, 52, 0.2, velocity).mono(), 48000, 0.0, 4096); };
    CHECK(brightness({{"hardness", 50}}, 100) > 1.3 * brightness({{"hardness", 0}}, 100));
    CHECK(brightness({{"hardness", 100}}, 100) > 1.3 * brightness({{"hardness", 50}}, 100));
    CHECK(brightness({{"velocity", 100}}, 127) > 1.2 * brightness({{"velocity", 100}}, 40));
}

TEST_CASE("pluck: strokes differ a little, but noise and position do not change the level much") {
    Bare rig;
    rig.note(0.0, 0.2, 60);
    rig.note(1.0, 0.2, 60);
    const Audio two = rig.render(1.2);
    CHECK(two.rms(0.0, 0.2) == Catch::Approx(two.rms(1.0, 1.2)).epsilon(0.1));
    CHECK(std::abs(two.left[960] - two.left[48000 + 960]) > 1.0e-5f);

    const double normal = string({}, 57, 0.5).rms();
    for (const Settings& s : {Settings{{"position", 2}}, Settings{{"position", 50}}, Settings{{"noise", 100}}, Settings{{"hardness", 100}}, Settings{{"hardness", 0}}, Settings{{"strings", 1}}}) {
        INFO(s.front().first << " " << s.front().second);
        CHECK(std::abs(toDb(string(s, 57, 0.5).rms() / normal)) < 9.0);
    }
}

TEST_CASE("pluck: leaves no constant offset behind") {
    for (const Settings& s : {Settings{}, Settings{{"noise", 100}}, Settings{{"buzz", 100}}}) {
        const Audio a = string(s, 40, 2.0);
        double sum = 0.0;
        for (std::size_t i = a.index(1.0); i < a.left.size(); ++i) sum += a.left[i];
        CHECK(std::abs(sum / 48000.0) < 2.0e-4);
    }
}

// ------------------------------------------------------------------------------------------- the body
TEST_CASE("pluck: bodies colour the sound, are equally loud and can be changed while playing") {
    const std::vector<int> chord = {45, 52, 57, 61, 64};
    const auto play = [&](int body) {
        Bare rig({{"body", body}, {"body_amount", 100}});
        rig.chord(0.0, 1.0, chord);
        return rig.render(1.0);
    };
    const Audio bare = play(0);
    std::vector<double> colours;
    for (int body = 1; body <= 6; ++body) {
        INFO("body " << body);
        const Audio a = play(body);
        CHECK(std::abs(toDb(a.rms() / bare.rms())) < 5.0);
        CHECK_FALSE(a.left == a.right);                     // the resonances lie apart in the stereo field
        colours.push_back(centroid(a.mono(), 48000, 0.1));
    }
    std::sort(colours.begin(), colours.end());
    CHECK(std::adjacent_find(colours.begin(), colours.end(), [](double a, double b) { return b < 1.005 * a; }) == colours.end());

    Bare rig({{"hardness", 0}, {"body_amount", 100}});
    rig.on(0.0, 45);
    double natural = rig.render(0.3).jump(0.05);
    for (const int body : {1, 5, 6, 0, 4}) {
        rig.set("body", body);
        const Audio change = rig.render(0.05), after = rig.render(0.2);
        INFO("to body " << body);
        natural = std::max(natural, after.jump());
        CHECK(change.jump() < 1.6 * natural);
        CHECK(after.rms() > 0.002);
    }
    CHECK(rig.allocations == 0);
}

// ----------------------------------------------------------------------------------------- the player
TEST_CASE("pluck: hammering on is softer than a new stroke and does not click") {
    const auto play = [](int mode) {
        Bare rig({{"mode", mode}, {"hardness", 20}});
        rig.note(0.0, 0.5, 57);
        rig.note(0.4, 0.4, 60);
        return rig.render(0.8);
    };
    const Audio stroke = play(1), hammered = play(2);
    CHECK(std::abs(centsBetween(frequencyNear(hammered.mono(), 48000, noteHz(60), 0.5, 0.2), noteHz(60))) < 3.0);
    CHECK(hammered.rms(0.45, 0.6) < 0.95 * stroke.rms(0.45, 0.6));
    CHECK(hammered.rms(0.45, 0.6) > 0.2 * stroke.rms(0.45, 0.6));
    CHECK(hammered.jump(0.3) < 1.2 * hammered.jump(0.0, 0.3));
}

TEST_CASE("pluck: spread puts low strings to the left and high ones to the right") {
    const auto balance = [](int pitch) {
        const Audio a = string({{"spread", 100}}, pitch, 0.3);
        double left = 0.0, right = 0.0;
        for (std::size_t i = 0; i < a.left.size(); ++i) {
            left += std::abs(a.left[i]);
            right += std::abs(a.right[i]);
        }
        return right / left;
    };
    CHECK(balance(36) < 0.5);
    CHECK(balance(60) == Catch::Approx(1.0).epsilon(0.02));
    CHECK(balance(84) > 2.0);
}

TEST_CASE("pluck: structure can change under sounding strings without a click") {
    const std::vector<std::pair<std::string, std::vector<double>>> changes = {{"stiffness", {60, 0, 100, 0}}, {"buzz", {50, 0}}, {"damping", {80, 10}}, {"pickup", {20, 0}}, {"mute", {60, 0}}, {"tone", {900, 20000}}, {"decay", {500, 9000}}, {"strings", {1, 0}}, {"detune", {40}}};
    for (const auto& [id, values] : changes) {
        INFO(id);
        Bare rig({{"hardness", 0}, {"decay", 30000}});
        rig.on(0.0, 50);
        const double natural = rig.render(0.3).jump(0.02);
        for (const double value : values) {
            rig.set(id, value);
            const Audio change = rig.render(0.15);
            CHECK(change.finite());
            CHECK(change.jump() < 2.2 * natural);
        }
        CHECK(rig.allocations == 0);
    }
}
