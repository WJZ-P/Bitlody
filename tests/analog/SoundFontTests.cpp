#include "devices/analog/SoundFont.h"

#include "Measure.h"
#include "Rig.h"
#include "SoundFontFile.h"

#include <catch_amalgamated.hpp>

#include <atomic>
#include <random>
#include <thread>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

constexpr int kPan = 17, kReleaseVolume = 38, kExclusiveClass = 57;        // generators

// Program 0: looped sine. 1: looped saw. 2: two samples panned hard. 3: a short noise-like sample without loop.
// Bank 128: a hi-hat pair that cuts each other off.
std::string testFont() {
    // 100 frames at 44.1 kHz are 441 Hz: 4 cents above A4, which the tests account for.
    std::vector<FontSample> samples = {fontTone(100, 40, 69), fontTone(400, 20, 45, 150, true, 0.3f), fontTone(100, 12, 69, 5, false)};
    samples.push_back(fontTone(50, 200, 81, 1, false));
    return FontWriter::write(samples, {
        {"Sine", 0, 0, {{0}}},
        {"Saw", 0, 1, {{1}}},
        {"Two sides", 0, 2, {{0, 0, 127, {{kPan, -500}}}, {1, 0, 127, {{kPan, 500}}}}},
        {"Short", 0, 3, {{2}}},
        {"Long Release", 1, 0, {{0, 0, 127, {{kReleaseVolume, 1200}}}}},
        {"Kit", 128, 0, {{3, 42, 42, {{kExclusiveClass, 1}}}, {0, 46, 46, {{kExclusiveClass, 1}, {kReleaseVolume, 1200}}}}},
    });
}
const TempFont& sharedFont() {
    static const TempFont font(testFont());
    return font;
}
Json choose(int program, int bank = 0) { return {{"file", sharedFont().path()}, {"bank", bank}, {"program", program}}; }

struct FontRig : Rig {
    explicit FontRig(const Json& what, double sampleRate = 48000.0) : Rig("soundfont", nullptr, sampleRate) {
        host.report = [this](const std::string& m) { messages.push_back(m); };
        state(what);
    }
    std::vector<std::string> messages;
};

}  // namespace

TEST_CASE("soundfont: lists what a file contains") {
    const auto list = listSoundFontPresets(sharedFont().path());
    REQUIRE(list);
    REQUIRE(list->size() == 6);
    CHECK(list->front().name == "Sine");
    CHECK((*list)[3].name == "Short");
    CHECK((*list)[3].program == 3);
    CHECK((*list)[4].bank == 1);
    CHECK(list->back().bank == 128);
    CHECK(list->back().name == "Kit");

    const auto missing = listSoundFontPresets("/no/such/file.sf2");
    REQUIRE_FALSE(missing);
    CHECK(missing.error().code == "not_found");
    const TempFont text("this is not a SoundFont at all");
    const auto broken = listSoundFontPresets(text.path());
    REQUIRE_FALSE(broken);
    CHECK(broken.error().code == "invalid_file");
}

TEST_CASE("soundfont: names in Latin-1 become readable text") {
    const TempFont font(FontWriter::write({fontTone(100, 10, 60)}, {{"Fl\xfcgel  ", 0, 0, {{0}}}}));
    const auto list = listSoundFontPresets(font.path());
    REQUIRE(list);
    CHECK(list->front().name == "Fl\xc3\xbcgel");
}

TEST_CASE("soundfont: in tune over the whole keyboard at any sample rate") {
    for (const double rate : {44100.0, 48000.0, 96000.0})
        for (const int pitch : {21, 40, 60, 69, 90, 108}) {
            FontRig rig(choose(0), rate);
            rig.note(0.0, 10.0, pitch);
            const double hz = noteHz(pitch) * 441.0 / 440.0;
            const auto audio = rig.render(2.0);
            INFO("rate " << rate << " pitch " << pitch);
            CHECK(std::abs(centsBetween(frequencyNear(audio.mono(), rate, hz, 0.6, 1.0), hz)) < 0.5);
            CHECK(audio.peak() > 0.05);
        }
}

TEST_CASE("soundfont: a transposed saw does not alias") {
    for (const int pitch : {40, 57, 69, 81, 93, 100}) {
        FontRig rig(choose(1));
        rig.note(0.0, 10.0, pitch);
        const double alias = worstAlias(rig.render(3.0).mono(), 48000, noteHz(pitch) * 110.25 / 110.0, 20, 18000);
        INFO("pitch " << pitch << ": " << alias << " dB");
        CHECK(alias < -70.0);
    }
}

TEST_CASE("soundfont: notes end after the key is released") {
    FontRig rig(choose(0));
    rig.note(0.0, 0.5, 60);
    const auto audio = rig.render(1.0);
    CHECK(audio.rms(0.2, 0.5) > 0.02);
    CHECK(audio.peak(0.8, 1.0) == 0.0);
    CHECK(rig.device->visuals.voices.load() == 0);

    SECTION("a longer release of the file or of the parameter is heard longer") {
        FontRig slow(choose(0, 1));
        slow.note(0.0, 0.5, 60);
        CHECK(slow.render(1.0).rms(0.8, 1.0) > 0.0005);
        FontRig scaled(choose(0, 1));
        scaled.set("release", 10);
        scaled.note(0.0, 0.5, 60);
        CHECK(scaled.render(1.0).peak(0.8, 1.0) == 0.0);
    }
    SECTION("the pedal holds them") {
        FontRig held(choose(0));
        held.control(0.0, 64, 1.0);
        held.note(0.0, 0.2, 60);
        held.control(1.0, 64, 0.0);
        const auto a = held.render(1.5);
        CHECK(a.rms(0.6, 0.9) > 0.02);
        CHECK(a.peak(1.3, 1.5) == 0.0);
    }
    SECTION("a sample without a loop ends by itself") {
        FontRig once(choose(3));
        once.note(0.0, 5.0, 69);
        CHECK(once.render(0.5).peak(0.1, 0.5) == 0.0);
        CHECK(once.device->visuals.voices.load() == 0);
    }
}

TEST_CASE("soundfont: velocity follows the 40 log curve of the specification") {
    const auto level = [](int velocity) {
        FontRig rig(choose(0));
        rig.note(0.0, 1.0, 69, velocity);
        return rig.render(0.5).rms(0.1, 0.5);
    };
    CHECK(toDb(level(64) / level(127)) == Catch::Approx(40.0 * std::log10(64.0 / 127.0)).margin(0.3));
    CHECK(toDb(level(20) / level(127)) == Catch::Approx(40.0 * std::log10(20.0 / 127.0)).margin(0.3));
}

TEST_CASE("soundfont: samples are panned, the kit cuts off its open hi-hat") {
    FontRig sides(choose(2));
    sides.note(0.0, 1.0, 69);
    const auto audio = sides.render(0.5);
    // The sine is on the left, the saw on the right.
    CHECK(centroid(audio.left, 48000, 0.05, 16384) < 500.0);
    CHECK(centroid(audio.right, 48000, 0.05, 16384) > 1000.0);

    FontRig kit(choose(0, 128));
    kit.note(0.0, 0.1, 46);
    const auto open = kit.render(0.5);
    CHECK(open.rms(0.3, 0.5) > 0.0005);
    kit.device->reset();
    FontRig cut(choose(0, 128));
    cut.note(0.0, 0.1, 46);
    cut.note(0.2, 0.05, 42);
    const auto closed = cut.render(0.8);
    CHECK(closed.peak(0.6, 0.8) == 0.0);
}

TEST_CASE("soundfont: bend, glide and legato move the pitch") {
    const auto at = [](const Audio& a, double seconds, double nearby) { return frequencyNear(a.mono(), 48000, nearby, seconds, 0.2); };
    const double a4 = 441.0;
    {
        FontRig rig(choose(0));
        rig.note(0.0, 2.0, 69);
        rig.bend(0.5, 1.0);
        rig.bend(1.0, -1.0);
        const auto audio = rig.render(1.5);
        CHECK(std::abs(centsBetween(at(audio, 0.65, a4 * 1.1225), a4 * std::exp2(2.0 / 12.0))) < 1.0);
        CHECK(std::abs(centsBetween(at(audio, 1.2, a4 * 0.8909), a4 * std::exp2(-2.0 / 12.0))) < 1.0);
    }
    {
        FontRig rig(choose(0));
        rig.set("mode", 2);
        rig.set("glide", 200);
        rig.note(0.0, 0.6, 69);
        rig.note(0.5, 1.0, 81);
        const auto audio = rig.render(1.2);
        CHECK(std::abs(centsBetween(at(audio, 0.9, 2.0 * a4), 2.0 * a4)) < 1.0);
        CHECK(audio.rms(0.55, 0.65) > 0.02);
        CHECK(audio.jump() < 0.12);
    }
}

TEST_CASE("soundfont: many notes, few voices and a change of program or file do not click") {
    // The steepest slope of the sines themselves is about 0.1 per frame here.
    FontRig rig(choose(0));
    rig.set("voices", 4);
    for (int i = 0; i < 24; ++i) rig.note(0.05 * i, 0.4, 60 + i % 7, 80);
    const auto stolen = rig.render(1.5);
    CHECK(stolen.jump() < 0.1);
    CHECK(stolen.finite());

    FontRig change(choose(0));
    change.note(0.0, 3.0, 57);
    change.render(0.5);
    change.state(choose(1));                    // same file: the note goes on
    const auto kept = change.render(0.5);
    CHECK(kept.rms(0.1, 0.5) > 0.02);
    CHECK(kept.jump() < 0.05);
    const TempFont other(testFont());
    change.state({{"file", other.path()}});     // another file: it fades
    const auto faded = change.render(0.5);
    CHECK(faded.jump() < 0.05);
    CHECK(faded.peak(0.1, 0.5) == 0.0);
    change.note(2.0, 0.5, 57);
    CHECK(change.render(1.0).peak() > 0.02);
    change.state(Json::object());
    CHECK(change.render(0.2).peak(0.1, 0.2) == 0.0);
}

TEST_CASE("soundfont: does not allocate and does not depend on the block size") {
    const auto play = [](int block) {
        FontRig rig(choose(2));
        rig.set("cutoff", 6000);
        rig.set("wheel_vibrato", 80);
        rig.chord(0.003, 0.3, {48, 55, 64}, 90);
        rig.control(0.1, 1, 0.7);
        rig.bend(0.2, 0.4);
        rig.chord(0.25, 0.2, {50, 57, 65, 70}, 70);
        auto audio = rig.render(0.8, block);
        CHECK(rig.allocations == 0);
        return audio;
    };
    const auto reference = play(512);
    CHECK(reference.peak() > 0.05);
    for (const int block : {1, 7, 64, 480, 4096}) {
        INFO("block " << block);
        CHECK(firstDifference(play(block), reference) == -1);
    }
}

TEST_CASE("soundfont: says what is wrong and stays silent") {
    const auto message = [](const Json& state) {
        FontRig rig(state);
        rig.note(0.0, 0.2, 60);
        CHECK(rig.render(0.3).peak() == 0.0);
        return rig.messages.empty() ? std::string() : rig.messages.front();
    };
    CHECK(message({{"file", "/no/such/font.sf2"}}).find("cannot be opened") != std::string::npos);
    CHECK(message({{"file", "f4"}}).find("media id") != std::string::npos);
    CHECK(message(Json::object()).empty());
    CHECK(message(Json(nullptr)).empty());
    CHECK(message({{"file", 12}, {"bank", "x"}}).empty());

    FontRig elsewhere(choose(77, 3));
    REQUIRE(elsewhere.messages.size() == 1);
    CHECK(elsewhere.messages.front().find("no program 77 in bank 3") != std::string::npos);
    elsewhere.note(0.0, 0.2, 60);
    CHECK(elsewhere.render(0.2).peak() > 0.02);
}

TEST_CASE("soundfont: damaged files are refused or play harmlessly") {
    const std::string good = testFont();
    const TempFont file(good);
    const auto survive = [&](const std::string& bytes) {
        file.write(bytes);
        FontRig rig({{"file", file.path()}, {"bank", 0}, {"program", 2}});
        rig.chord(0.0, 0.03, {20, 46, 60, 100});
        CHECK(rig.render(0.05).finite());
        CHECK((listSoundFontPresets(file.path()).ok() || !rig.messages.empty()));
        return rig.messages;
    };
    SECTION("cut off at any point") {
        for (std::size_t size = 0; size < good.size(); size += size < 200 ? 7 : size + 2400 > good.size() ? 61 : 9001) CHECK_FALSE(survive(good.substr(0, size)).empty());
    }
    SECTION("with wrong bytes in its tables") {
        std::mt19937 random(7);
        const std::size_t tables = good.find("pdta");
        for (int i = 0; i < 150; ++i) {
            std::string bad = good;
            for (int k = 0; k < 3; ++k) bad[tables + random() % (bad.size() - tables)] = static_cast<char>(random());
            survive(bad);
        }
        for (int i = 0; i < 50; ++i) {
            std::string bad = good;
            bad[random() % 120] = static_cast<char>(random());
            survive(bad);
        }
    }
}

TEST_CASE("soundfont: one thread changes file and program while another one plays") {
    const TempFont other(testFont());
    FontRig rig(choose(0));
    std::atomic<bool> done{false};
    std::thread editor([&] {
        for (int i = 0; i < 200; ++i) rig.state(i % 3 == 0 ? Json{{"file", other.path()}, {"program", i % 4}} : i % 7 == 0 ? Json::object() : choose(i % 4, i % 5 == 0 ? 128 : 0));
        done = true;
    });
    double peak = 0.0;
    bool finite = true;
    for (int i = 0; i < 40 || !done; ++i) {
        rig.note(rig.now(), 0.05, 36 + 5 * i % 50);
        const Audio audio = rig.render(0.01, 64);
        finite = finite && audio.finite();
        peak = std::max(peak, audio.peak());
    }
    editor.join();
    CHECK(finite);
    CHECK(peak > 0.01);
    CHECK(peak < 5.0);
    CHECK(rig.allocations == 0);
}
