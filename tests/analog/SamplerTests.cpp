// The "sampler": recordings come out as they went in, wherever they start, end, loop and turn around.
#include "Measure.h"
#include "Rig.h"

#include <catch_amalgamated.hpp>

#include <atomic>
#include <functional>
#include <random>
#include <thread>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

AudioDataPtr recording(double seconds, double rate, const std::function<double(double)>& left, const std::function<double(double)>& right = nullptr) {
    AudioData d = AudioData::silence(right ? 2 : 1, static_cast<std::int64_t>(std::llround(seconds * rate)), rate);
    for (std::size_t i = 0; i < d.channels[0].size(); ++i) {
        d.channels[0][i] = static_cast<float>(left(static_cast<double>(i) / rate));
        if (right) d.channels[1][i] = static_cast<float>(right(static_cast<double>(i) / rate));
    }
    return std::make_shared<const AudioData>(std::move(d));
}
std::function<double(double)> wave(double hz, double level = 0.5) {
    return [=](double t) { return level * std::sin(2.0 * std::numbers::pi * hz * t); };
}
// Tells where in the file one is: 0 at the start, 1 at the end.
AudioDataPtr ruler(double seconds = 1.0) {
    return recording(seconds, 48000, [=](double t) { return t / seconds; });
}

// Nothing between the recording and the output; the recording is the media file "f4".
struct Tape : Rig {
    explicit Tape(AudioDataPtr audio, Json state = Json::object(), double sampleRate = 48000.0) : Rig("sampler", nullptr, sampleRate), media(std::move(audio)) {
        host.loadMedia = [this](MediaId id) { return id.str() == "f4" ? media : nullptr; };
        host.report = [this](const std::string& m) { messages.push_back(m); };
        set("gain", 0);
        set("velocity", 0);
        set("loop_fade", 0);
        set("wheel_vibrato", 0);
        if (media) load(std::move(state));
    }
    void load(Json s) {
        s["sample"] = "f4";
        state(s);
    }
    AudioDataPtr media;
    std::vector<std::string> messages;
};
double at(const Audio& a, double seconds) { return a.left[a.index(seconds)]; }

}  // namespace

// ----------------------------------------------------------------------------------- interpolation
TEST_CASE("sampler: at its root key a recording comes out exactly as it is") {
    std::mt19937 random(7);
    const auto noise = [&](double) { return static_cast<double>(random()) / 4294967296.0 - 0.5; };
    const AudioDataPtr stereo = recording(0.3, 48000, noise, noise);
    Tape tape(stereo, {{"root", 67}});
    tape.on(0.0, 67);
    const Audio audio = tape.render(0.4);
    double worst = 0.0;
    for (std::size_t i = 200; i < stereo->channels[0].size() - 200; ++i)
        worst = std::max({worst, std::abs(static_cast<double>(audio.left[i]) - stereo->channels[0][i]), std::abs(static_cast<double>(audio.right[i]) - stereo->channels[1][i])});
    CHECK(worst < 1.0e-6);
    CHECK(audio.peak(0.301) == 0.0);
    CHECK(tape.device->visuals.voices.load() == 0);         // a recording that is over frees its voice
}

TEST_CASE("sampler: recordings at any sample rate sound right at any other") {
    for (const double file : {11025.0, 44100.0, 96000.0})
        for (const double device : {44100.0, 48000.0, 192000.0}) {
            INFO(file << " Hz file, " << device << " Hz device");
            Tape tape(recording(2.0, file, wave(1000)), {}, device);
            tape.on(0.0, 60);
            const auto mono = tape.render(1.6).mono();
            CHECK(std::abs(centsBetween(frequencyNear(mono, device, 1000, 0.3, 1.0), 1000)) < 0.01);
            CHECK(amplitudeAt(mono, device, 1000, 0.3, 1.0) == Catch::Approx(0.5).epsilon(0.005));
            CHECK(worstAlias(mono, device, 1000, 20, 20000) < -85.0);
        }
}

TEST_CASE("sampler: transposing neither lets high notes fold back nor leaves echoes of low ones") {
    for (const int interval : {-36, -12, -5, 1, 4, 7, 9, 12, 19, 24, 36, 47}) {
        const double speed = std::exp2(interval / 12.0);
        // What stays below 15 kHz is kept, what goes beyond 29 kHz disappears.
        for (const double hz : {200.0, 1000.0, 3000.0, 7000.0, 14000.0, 20000.0}) {
            const double heard = hz * speed;
            if (heard > 15000.0 && heard < 29000.0) continue;
            INFO(hz << " Hz moved by " << interval << " semitones to " << heard);
            Tape tape(recording(std::max(0.5, 0.5 * speed), 48000, wave(hz)));
            tape.on(0.0, 60 + interval);
            const auto mono = tape.render(0.45).mono();
            const auto spectra = spectrum(mono, 4800, 16384);
            const double peak = *std::max_element(spectra.begin(), spectra.end());
            if (heard >= 29000.0) {
                CHECK(toDb(peak / 0.5) < -60.0);
                continue;
            }
            CHECK(std::abs(toDb(amplitudeAt(mono, 48000, heard, 0.1, 0.34) / 0.5)) < 1.0);
            double echo = 0.0;
            for (std::size_t i = 0; i < spectra.size(); ++i)
                if (std::abs(static_cast<double>(i) * 48000.0 / 16384.0 - heard) > 30.0) echo = std::max(echo, spectra[i]);
            CHECK(toDb(echo / 0.5) < -70.0);
        }
    }
}

TEST_CASE("sampler: tune, fine and key tracking") {
    const auto pitch = [](const std::vector<std::pair<std::string, double>>& settings, int key, double expected) {
        Tape tape(recording(3.0, 48000, wave(440)), {{"root", 69}});
        for (const auto& [id, value] : settings) tape.set(id, value);
        tape.on(0.0, key);
        return centsBetween(frequencyNear(tape.render(0.8).mono(), 48000, 440.0 * std::exp2(expected / 1200.0), 0.1, 0.6), 440.0);
    };
    CHECK(pitch({}, 69, 0) == Catch::Approx(0).margin(0.02));
    CHECK(pitch({}, 74, 500) == Catch::Approx(500).margin(0.02));
    CHECK(pitch({{"tune", -7}}, 69, -700) == Catch::Approx(-700).margin(0.02));
    CHECK(pitch({{"fine", 31}}, 69, 31) == Catch::Approx(31).margin(0.02));
    CHECK(pitch({{"key_track", 0}}, 81, 0) == Catch::Approx(0).margin(0.02));
    CHECK(pitch({{"key_track", 50}}, 81, 600) == Catch::Approx(600).margin(0.02));
}

// -------------------------------------------------------------------------------- start, end, loop
TEST_CASE("sampler: plays the part between start and end, also backwards") {
    const auto play = [](Json state) {
        Tape tape(ruler(), std::move(state));
        tape.on(0.0, 60);
        return tape.render(1.1);
    };
    const Audio part = play({{"start", 0.25}, {"end", 0.75}});
    CHECK(at(part, 0.1) == Catch::Approx(0.35).margin(0.001));
    CHECK(at(part, 0.4) == Catch::Approx(0.65).margin(0.001));
    CHECK(part.peak(0.5005) == 0.0);
    CHECK(part.jump(0.01) < 0.01);                                      // fades out within the last two milliseconds
    const Audio back = play({{"start", 0.25}, {"end", 0.75}, {"reverse", true}});
    CHECK(at(back, 0.1) == Catch::Approx(0.65).margin(0.001));
    CHECK(at(back, 0.4) == Catch::Approx(0.35).margin(0.001));
    CHECK(back.peak(0.5005) == 0.0);
    CHECK(back.jump() < 0.03);                                          // starts in mid-air, so it fades in
    CHECK(firstDifference(play({{"start", 0.75}, {"end", 0.25}}), part) == -1);        // the wrong way round
    const Audio tiny = play({{"start", 0.5}, {"end", 0.5}});
    CHECK(tiny.finite());
    CHECK(tiny.peak(0.01) == 0.0);
}

TEST_CASE("sampler: loops forwards and back and forth") {
    const auto play = [](Json state, double seconds) {
        Tape tape(ruler(), std::move(state));
        tape.on(0.0, 60);
        return tape.render(seconds);
    };
    const Json seam = {{"loopStart", 0.2}, {"loopEnd", 0.5}};
    Json forward = seam, pingpong = seam, backwards = seam;
    forward["loop"] = "forward";
    pingpong["loop"] = "pingpong";
    backwards["loop"] = "forward";
    backwards["reverse"] = true;
    const Audio f = play(forward, 3.0), p = play(pingpong, 3.0), b = play(backwards, 3.0);
    for (double t = 0.05; t < 3.0; t += 0.0713) {
        INFO("at " << t);
        CHECK(at(f, t) == Catch::Approx(t < 0.5 ? t : 0.2 + std::fmod(t - 0.2, 0.3)).margin(0.02));
        const double swing = std::fmod(std::max(0.0, t - 0.2), 0.6);
        CHECK(at(p, t) == Catch::Approx(t < 0.2 ? t : 0.2 + (swing < 0.3 ? swing : 0.6 - swing)).margin(0.002));
        CHECK(at(b, t) == Catch::Approx(t < 0.8 ? 1.0 - t : 0.5 - std::fmod(t - 0.5, 0.3)).margin(0.02));
    }
    CHECK(p.jump(0.01) < 0.001);                                        // turning round needs no crossfade
    CHECK(f.jump(0.01) > 0.05);
    // Without loop points the whole part between start and end is repeated.
    CHECK(at(play({{"loop", "forward"}, {"start", 0.4}, {"end", 0.6}}, 1.0), 0.5) == Catch::Approx(0.5).margin(0.002));
}

TEST_CASE("sampler: the crossfade hides the seam of a loop") {
    // 440 Hz for 0.3217 s is no whole number of cycles: without a fade the seam is a hard jump.
    const auto play = [](double fade, double loopStart, double loopEnd) {
        Tape tape(recording(1.0, 48000, wave(440)), {{"loop", "forward"}, {"loopStart", loopStart}, {"loopEnd", loopEnd}});
        tape.set("loop_fade", fade);
        tape.on(0.0, 60);
        return tape.render(2.0);
    };
    const double natural = 2.0 * std::numbers::pi * 440.0 / 48000.0 * 0.5;
    CHECK(play(0, 0.3, 0.6217).jump(0.01) > 3.0 * natural);
    CHECK(play(30, 0.3, 0.6217).jump(0.01) < 1.6 * natural);            // blends with what lies in front of the loop
    CHECK(play(30, 0.0, 0.3217).jump(0.01) < 1.6 * natural);            // or behind it, when it starts at the beginning
    const Audio whole = play(30, 0.0, 1.0);                             // or not at all, when there is nothing to blend with
    CHECK(whole.finite());
    CHECK(whole.rms(1.2, 1.9) == Catch::Approx(0.5 / std::sqrt(2.0)).epsilon(0.05));
    CHECK(play(1000, 0.4, 0.45).peak() < 0.8);                          // a fade longer than the loop
}

TEST_CASE("sampler: single cycles make an oscillator that is in tune and clean") {
    for (const int length : {37, 100, 600}) {
        const double hz = 48000.0 / length;
        const AudioDataPtr cycle = recording(length / 48000.0, 48000, [=](double t) {
            double x = 0.0;
            for (int k = 1; k <= 12; ++k) x += 0.25 / k * std::sin(2.0 * std::numbers::pi * k * hz * t);
            return x;
        });
        for (const int key : {48, 60, 67, 84}) {
            INFO(length << " frames, key " << key);
            Tape tape(cycle, {{"loop", "forward"}});
            tape.on(0.0, key);
            const auto mono = tape.render(2.0).mono();
            const double expected = hz * std::exp2((key - 60) / 12.0);
            if (expected > 6000.0) continue;
            CHECK(std::abs(centsBetween(frequencyNear(mono, 48000, expected, 0.5, 1.0), expected)) < 0.05);
            CHECK(worstAlias(mono, 48000, expected, 20, 18000) < -60.0);
        }
    }
}

// ------------------------------------------------------------------------------- one-shot and slices
TEST_CASE("sampler: one-shot notes ignore the end of the key and the loop") {
    Tape tape(recording(0.6, 48000, wave(300)), {{"loop", "forward"}});
    tape.set("one_shot", 1);
    CHECK(tape.device->tailSeconds() == Catch::Approx(0.6));
    tape.note(0.0, 0.05, 60);
    const Audio whole = tape.render(0.8);
    CHECK(whole.rms(0.4, 0.55) == Catch::Approx(0.5 / std::sqrt(2.0)).epsilon(0.02));
    CHECK(whole.peak(0.601) == 0.0);
    tape.note(0.8, 0.05, 60);
    tape.event(1.0, Event::Type::allNotesOff);
    const Audio stopped = tape.render(0.8);
    CHECK(stopped.rms(0.1, 0.19) > 0.3);
    CHECK(stopped.peak(0.5) == 0.0);
    tape.set("one_shot", 0);
    CHECK(tape.device->tailSeconds() == Catch::Approx(0.18));
}

TEST_CASE("sampler: slices lie on the keys from C2 upwards at their own pitch") {
    const Json state = {{"slices", {0.5, 0.0, 0.8, 0.8, 1.5, "x"}}};        // not in order, with a double and nonsense
    for (int key = 34; key <= 40; ++key) {
        INFO("key " << key);
        Tape tape(ruler(), state);
        tape.on(0.0, key);
        const Audio audio = tape.render(0.6);
        if (key < 36 || key > 38) {
            CHECK(audio.peak() == 0.0);
            continue;
        }
        const double start = key == 36 ? 0.0 : key == 37 ? 0.5 : 0.8, end = key == 36 ? 0.5 : key == 37 ? 0.8 : 1.0;
        CHECK(at(audio, 0.05) == Catch::Approx(start + 0.05).margin(0.001));
        CHECK(at(audio, end - start - 0.01) == Catch::Approx(end - 0.01).margin(0.001));
        CHECK(audio.peak(end - start + 0.001) == 0.0);
    }
    const auto names = analogDevice("sampler").noteNames(state);
    REQUIRE(names.size() == 3);
    CHECK(names.front() == std::pair<int, std::string>(36, "Slice 1"));
    CHECK(names.back() == std::pair<int, std::string>(38, "Slice 3"));
    CHECK(analogDevice("sampler").noteNames(Json(nullptr)).empty());
    Json many = Json::array();
    for (int i = 0; i < 300; ++i) many.push_back(i / 300.0);
    CHECK(analogDevice("sampler").noteNames({{"slices", many}}).size() == 92);      // up to the last key
}

// ------------------------------------------------------------------------------------- the recording
TEST_CASE("sampler: stereo stays stereo, mono is in the middle, the panel sees the place") {
    Tape tape(recording(1.0, 48000, wave(300, 0.4), wave(500, 0.2)));
    tape.on(0.0, 60);
    const Audio audio = tape.render(0.5);
    CHECK(amplitudeAt(audio.left, 48000, 300, 0.1, 0.3) == Catch::Approx(0.4).epsilon(0.01));
    CHECK(amplitudeAt(audio.left, 48000, 500, 0.1, 0.3) < 0.001);
    CHECK(amplitudeAt(audio.right, 48000, 500, 0.1, 0.3) == Catch::Approx(0.2).epsilon(0.01));
    CHECK(tape.device->visuals.values[0].load() == Catch::Approx(0.5).margin(0.01));
    CHECK(tape.device->visuals.values[1].load() == -1.0f);

    Tape mono(ruler(), {{"reverse", true}});
    mono.on(0.0, 60);
    const Audio middle = mono.render(0.25);
    CHECK(middle.left == middle.right);
    CHECK(mono.device->visuals.values[0].load() == Catch::Approx(0.75).margin(0.01));       // counted from the start of the file
}

TEST_CASE("sampler: the filter works on recordings too") {
    const auto level = [](int type) {
        Tape tape(recording(1.0, 48000, [](double t) { return wave(200, 0.2)(t) + wave(5000, 0.2)(t); }));
        tape.set("filter_type", type);
        tape.set("cutoff", 1000);
        tape.set("resonance", 0);
        tape.on(0.0, 60);
        const auto mono = tape.render(0.5).mono();
        return std::pair(toDb(amplitudeAt(mono, 48000, 200, 0.1, 0.3) / 0.2), toDb(amplitudeAt(mono, 48000, 5000, 0.1, 0.3) / 0.2));
    };
    CHECK(level(0).second == Catch::Approx(0.0).margin(0.01));
    CHECK(level(1).first == Catch::Approx(0.0).margin(0.1));
    CHECK(level(1).second < -25.0);
    CHECK(level(3).first < -25.0);
    CHECK(level(3).second == Catch::Approx(0.0).margin(0.2));
}

TEST_CASE("sampler: says what is missing, stays silent and recovers") {
    Tape tape(nullptr);
    tape.state({{"sample", "f4"}});
    REQUIRE(tape.messages.size() == 1);
    CHECK(tape.messages.front().find("f4") != std::string::npos);
    tape.on(0.0, 60);
    CHECK(tape.render(0.1).peak() == 0.0);
    CHECK(tape.device->visuals.voices.load() == 0);
    tape.media = std::make_shared<const AudioData>();                   // an empty file
    tape.state({{"sample", "f4"}});
    CHECK(tape.messages.size() == 2);
    tape.media = ruler();
    tape.state({{"sample", "f4"}});
    CHECK(tape.messages.size() == 2);
    tape.on(0.1, 60);
    CHECK(tape.render(0.5).peak() > 0.3);

    std::string asked;
    tape.host.loadFile = [&](const std::string& path) { asked = path; return ruler(); };
    tape.state({{"sample", "/music/kick 1.wav"}});
    CHECK(asked == "/music/kick 1.wav");
    CHECK(tape.messages.size() == 2);
}

TEST_CASE("sampler: everything in the state can change under a sounding note") {
    const auto tone = wave(150, 0.5);
    const double natural = 2.0 * std::numbers::pi * 150.0 / 48000.0 * 0.5;
    Tape tape(recording(2.0, 48000, tone), {{"loop", "forward"}, {"loopStart", 0.1}, {"loopEnd", 0.9}});
    tape.set("loop_fade", 20);
    tape.on(0.0, 60);
    tape.render(0.3);
    const std::vector<Json> goesOn = {
        {{"loop", "forward"}, {"loopStart", 0.02}, {"loopEnd", 0.04}},      // the place it is at is outside the new loop
        {{"loop", "forward"}, {"loopStart", 0.5}, {"loopEnd", 0.502}},      // a few cycles
        {{"loop", "pingpong"}, {"loopStart", 0.3}, {"loopEnd", 0.6}},
        {{"loop", "forward"}, {"start", 0.2}, {"end", 0.8}, {"root", 60}},
        {{"loop", "off"}},
    };
    for (const Json& state : goesOn) {
        INFO(state.dump());
        tape.load(state);
        const Audio audio = tape.render(0.15);
        CHECK(audio.rms(0.05) > 0.25);
        CHECK(audio.jump() < 2.2 * natural);
        CHECK(tape.allocations == 0);
    }
    // Another recording or direction: the old note makes room.
    tape.load({{"loop", "forward"}, {"reverse", true}});
    const Audio gone = tape.render(0.1);
    CHECK(gone.jump() < 1.2 * natural);
    CHECK(gone.peak(0.01) == 0.0);
    tape.on(tape.now(), 60);
    tape.render(0.1);
    tape.media = recording(1.0, 48000, wave(200));
    tape.load(Json::object());
    CHECK(tape.render(0.1).peak(0.01) == 0.0);
    tape.on(tape.now(), 60);
    CHECK(tape.render(0.2).rms(0.05) > 0.3);
    CHECK(tape.allocations == 0);
}

TEST_CASE("sampler: recordings are released when nothing plays them any more") {
    std::weak_ptr<const AudioData> first;
    Tape tape(ruler());
    first = tape.media;
    tape.on(0.0, 60);
    tape.render(0.1);
    tape.media = ruler();
    tape.load(Json::object());
    CHECK_FALSE(first.expired());               // the note still fades
    tape.render(0.1);
    tape.load(Json::object());
    tape.render(0.1);
    tape.load(Json::object());
    CHECK(first.expired());
}

TEST_CASE("sampler: one thread changes the state while another one plays") {
    const std::vector<AudioDataPtr> files = {ruler(0.05), recording(0.5, 44100, wave(440)), recording(0.002, 48000, wave(1000), wave(500))};
    Tape tape(files[0]);
    std::atomic<bool> done{false};
    std::thread editor([&] {
        std::mt19937 random(11);
        const auto unit = [&] { return static_cast<double>(random()) / 4294967296.0; };
        const std::array<const char*, 3> loops = {"off", "forward", "pingpong"};
        for (int i = 0; i < 300; ++i) {
            tape.media = files[random() % files.size()];
            Json s = {{"loop", loops[random() % 3]}, {"loopStart", unit()}, {"loopEnd", unit()}, {"start", unit()}, {"end", unit()}, {"reverse", random() % 2 == 0}};
            if (random() % 4 == 0) s["slices"] = {unit(), unit(), unit()};
            tape.load(s);
        }
        done = true;
    });
    double peak = 0.0;
    bool finite = true;
    for (int i = 0; i < 40 || !done; ++i) {
        tape.note(tape.now(), 0.05, 30 + 7 * i % 60);
        const Audio audio = tape.render(0.01, 64);
        finite = finite && audio.finite();
        peak = std::max(peak, audio.peak());
    }
    editor.join();
    CHECK(finite);
    CHECK(peak > 0.1);
    CHECK(peak < 20.0);
    CHECK(tape.allocations == 0);
}
