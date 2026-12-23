#include "Harness.h"
#include "devices/effects/Sync.h"

#include <catch_amalgamated.hpp>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

double note(const char* name) { return fx::kLengthChoice.at(name); }
constexpr double kSame = 1.0e-6;
constexpr std::size_t kBeat = 24000, kSixteenth = 6000, kFade = 130;        // frames at 120 bpm; the crossfades take 2.5 ms

// Largest difference between a stretch of the output and a place in the input.
double unlike(const std::vector<float>& out, std::size_t at, const std::vector<float>& in, std::size_t from, std::size_t frames) {
    double d = 0.0;
    for (std::size_t i = 0; i < frames; ++i) d = std::max(d, static_cast<double>(std::abs(out[at + i] - in[from + i])));
    return d;
}

}  // namespace

TEST_CASE("stutter: repeats the slice at the place it is told to") {
    Rig rig("stutter");         // the last beat of every bar, in sixteenths
    rig.info.playing = true;
    const auto in = stereoNoise(0.4, 9 * kBeat);
    const auto out = rig.run(in, 200);
    for (const std::size_t bar : {std::size_t{0}, std::size_t{4}}) {
        const std::size_t start = (bar + 3) * kBeat;
        INFO("bar at beat " << bar);
        CHECK(unlike(out.l, bar * kBeat + kFade, in.l, bar * kBeat + kFade, 3 * kBeat - kFade) < kSame);     // untouched before
        CHECK(unlike(out.l, start, in.l, start, kSixteenth) < kSame);                                        // the slice itself
        for (std::size_t repeat = 1; repeat < 4; ++repeat) {
            INFO("repeat " << repeat);
            CHECK(unlike(out.l, start + repeat * kSixteenth + kFade, in.l, start + kFade, kSixteenth - kFade) < kSame);
            CHECK(unlike(out.r, start + repeat * kSixteenth + kFade, in.r, start + kFade, kSixteenth - kFade) < kSame);
        }
        if (bar == 0) CHECK(unlike(out.l, start + kBeat + kFade, in.l, start + kBeat + kFade, kBeat) < kSame);
    }
}

TEST_CASE("stutter: hold repeats what was just heard") {
    Rig rig("stutter", {{"chance", 0}, {"grid", note("1/8")}});
    rig.info.playing = true;
    const auto in = stereoNoise(0.4, 6 * kBeat);
    Stereo out = in;
    const std::size_t press = 2 * kBeat + 5000, lift = 4 * kBeat + 700, slice = kBeat / 2;
    rig.run(out.l.data(), out.r.data(), static_cast<int>(press), 128);
    rig.set("hold", 1);
    rig.run(out.l.data() + press, out.r.data() + press, static_cast<int>(lift - press), 128);
    rig.set("hold", 0);
    rig.run(out.l.data() + lift, out.r.data() + lift, static_cast<int>(out.size() - lift), 128);
    CHECK(unlike(out.l, 0, in.l, 0, press) < kSame);
    // The slice before the press, on the grid: from 1.5 to 2.0 beats.
    CHECK(unlike(out.l, press + kFade, in.l, press - slice + kFade, slice - 5000 - kFade) < kSame);
    for (std::size_t at = 2 * kBeat + slice; at + slice <= 4 * kBeat; at += slice) CHECK(unlike(out.l, at + kFade, in.l, 2 * kBeat - slice + kFade, slice - kFade) < kSame);
    CHECK(unlike(out.l, lift + kFade, in.l, lift + kFade, out.size() - lift - kFade) < kSame);
}

TEST_CASE("stutter: chance is the same in every playback") {
    const auto places = [](double variation, double chance, double startBeat, std::size_t beats) {
        Rig rig("stutter", {{"interval", note("1/4")}, {"offset", 0}, {"length", note("1/8")}, {"chance", chance}, {"variation", variation}});
        rig.info.playing = true;
        rig.info.beat = startBeat;
        std::vector<bool> list;
        for (std::size_t beat = 0; beat < beats; ++beat) {
            rig.run(Stereo(480));
            list.push_back(rig.device->visuals.values[0].load() > 0.5f);
            rig.run(Stereo(kBeat - 480));
        }
        return list;
    };
    const auto a = places(1, 40, 0, 200), b = places(1, 40, 0, 200), other = places(2, 40, 0, 200), later = places(1, 40, 100, 100);
    CHECK(a == b);
    CHECK(a != other);
    CHECK(std::equal(later.begin(), later.end(), a.begin() + 100));
    const auto count = std::count(a.begin(), a.end(), true);
    CHECK(count > 55);
    CHECK(count < 105);
    CHECK(std::count(a.begin(), a.end(), false) == 200 - count);
}

TEST_CASE("stutter: gate, decay and pitch drop") {
    const auto in = stereoSine(1000, 0.5, 4 * kBeat);
    const std::size_t start = 3 * kBeat;
    Rig gated("stutter", {{"gate", 50}});
    gated.info.playing = true;
    const auto a = gated.run(in);
    for (std::size_t slice = 0; slice < 4; ++slice) {
        CHECK(peak(a.l, start + slice * kSixteenth + kFade, start + slice * kSixteenth + kSixteenth / 2 - kFade) == Catch::Approx(0.5).epsilon(0.01));
        CHECK(peak(a.l, start + slice * kSixteenth + kSixteenth / 2 + kFade, start + (slice + 1) * kSixteenth - 1) < kSame);
    }
    Rig falling("stutter", {{"grid", note("1/8")}, {"length", note("1/2")}, {"offset", 8}, {"drop", 12}, {"decay", 50}});
    falling.info.playing = true;
    const auto b = falling.run(in);
    for (std::size_t repeat = 1; repeat < 3; ++repeat) {
        const std::size_t at = 2 * kBeat + repeat * kBeat / 2;
        const double hz = 1000.0 * std::pow(0.5, static_cast<double>(repeat));
        INFO("repeat " << repeat);
        CHECK(std::abs(tone(b.l, hz, 48000, at + kFade, at + kBeat / 2)) == Catch::Approx(0.5 * std::pow(0.5, static_cast<double>(repeat))).epsilon(0.02));
    }
}

TEST_CASE("stutter: a loop inside a stutter goes on stuttering") {
    Rig rig("stutter");
    rig.info.playing = true;
    const auto in = stereoNoise(0.4, 12 * kBeat);
    Stereo out = in;
    // The loop is the last beat of the bar: exactly the stutter.
    rig.run(out.l.data(), out.r.data(), static_cast<int>(4 * kBeat), 128);
    for (std::size_t pass = 0; pass < 6; ++pass) {
        const std::size_t at = (4 + pass) * kBeat;
        rig.info.beat = 3.0;
        rig.run(out.l.data() + at, out.r.data() + at, static_cast<int>(kBeat), 128);
        INFO("pass " << pass);
        CHECK(unlike(out.l, at + kFade, in.l, at + kFade, kSixteenth - kFade) < kSame);      // each pass catches its own slice
        for (std::size_t repeat = 1; repeat < 4; ++repeat) CHECK(unlike(out.l, at + repeat * kSixteenth + kFade, in.l, at + kFade, kSixteenth - kFade) < kSame);
    }
}

TEST_CASE("stutter: long slices are shortened to what it can remember") {
    Rig rig("stutter", {{"interval", note("8/1")}, {"offset", 0}, {"length", note("8/1")}, {"grid", note("4/1")}});       // 4 bars at 60 bpm: 16 s
    rig.info.playing = true;
    rig.info.bpm = 60.0;
    const auto in = stereoNoise(0.4, 48000 * 13);
    const auto out = rig.run(in);
    CHECK(unlike(out.l, 48000 * 4 + kFade, in.l, kFade, 48000 * 4 - kFade) < kSame);     // a slice of 4 s
    CHECK(unlike(out.l, 48000 * 8 + kFade, in.l, kFade, 48000 * 4 - kFade) < kSame);
}

TEST_CASE("stutter: starting or looping in the middle of a stutter catches the next slice") {
    Rig rig("stutter");
    rig.info.playing = true;
    const auto in = stereoNoise(0.4, 4 * kBeat);
    Stereo out = in;
    for (std::size_t pass = 0; pass < 3; ++pass) {      // from 3.1 to 4.0: the first slice begins before that
        const std::size_t at = pass * kBeat, length = kBeat * 9 / 10, first = kSixteenth - kBeat / 10;
        rig.info.beat = 3.1;
        rig.run(out.l.data() + at, out.r.data() + at, static_cast<int>(length), 128);
        INFO("pass " << pass);
        CHECK(unlike(out.l, at + kFade, in.l, at + kFade, first + kSixteenth - kFade) < kSame);
        for (std::size_t repeat = 1; repeat < 3; ++repeat) CHECK(unlike(out.l, at + first + repeat * kSixteenth + kFade, in.l, at + first + kFade, kSixteenth - kFade) < kSame);
    }
    // Held from the very first moment, there is no slice before it either.
    Rig held("stutter", {{"hold", 1}});
    held.info.playing = true;
    held.info.beat = 0.1;
    const auto b = held.run(in);
    const std::size_t first = kSixteenth - kBeat / 10;
    CHECK(unlike(b.l, 0, in.l, 0, first + kSixteenth) < kSame);
    for (std::size_t repeat = 1; repeat < 8; ++repeat) CHECK(unlike(b.l, first + repeat * kSixteenth + kFade, in.l, first + kFade, kSixteenth - kFade) < kSame);
}
