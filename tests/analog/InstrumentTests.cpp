// What all instruments of this module promise, whatever they sound like.
#include "Measure.h"
#include "Rig.h"
#include "SoundFontFile.h"

#include <catch_amalgamated.hpp>

#include <cstdint>
#include <limits>
#include <random>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

const std::vector<std::string> kTypes = {"poly", "sampler", "soundfont", "pluck"};

// Ready to play: the SoundFont player gets a file with a mellow sustained tone (4 cents above its key).
std::unique_ptr<Rig> ready(const std::string& type, const DevicePreset* preset = nullptr, double sampleRate = 48000.0) {
    static const TempFont font([] {
        constexpr int releaseVolume = 38;
        return FontWriter::write({fontTone(100, 60, 69, 4, true, 0.4f)}, {{"Tone", 0, 0, {{0, 0, 127, {{releaseVolume, -1800}}}}}});
    }());
    auto rig = std::make_unique<Rig>(type, preset, sampleRate);
    if (type == "soundfont") rig->state({{"file", font.path()}});
    return rig;
}
// Without everything that moves the pitch on purpose. The returned factor is what the font is out of tune.
double tune(Rig& rig) {
    if (rig.spec.type == "poly") {
        rig.set("osc_mix", 0);
        rig.set("drift", 0);
        rig.set("sustain", 100);
    }
    if (rig.spec.type == "pluck") {
        rig.set("tension", 0);
        rig.set("decay", 30000);
        rig.set("decay_key", 0);
        rig.set("body", 0);
    }
    return rig.spec.type == "soundfont" ? 441.0 / 440.0 : 1.0;
}
// One-shot samples go on after the key is up, and two octaves below their root four times as long.
double tailOf(const Rig& rig, const DevicePreset& preset) {
    return rig.device->tailSeconds() * (preset.params.count("one_shot") ? 4.0 : 1.0) + 0.1;
}
int denormals(const Audio& a) {
    int n = 0;
    for (const auto* side : {&a.left, &a.right})
        for (const float x : *side) n += x != 0.0f && std::abs(x) < std::numeric_limits<float>::min() ? 1 : 0;
    return n;
}

}  // namespace

TEST_CASE("analog: every preset plays a chord at a healthy level and falls silent afterwards") {
    for (const DeviceSpec& spec : analogDevices())
        for (const DevicePreset& preset : spec.presets) {
            INFO(spec.type << " \"" << preset.name << "\"");
            const auto rig = ready(spec.type, &preset);
            const double tail = tailOf(*rig, preset);
            rig->chord(0.0, 1.5, {48, 60, 64, 67}, 100);
            const Audio held = rig->render(1.5), after = rig->render(tail + 0.2);
            CHECK(held.finite());
            CHECK(after.finite());
            CHECK(toDb(std::max(held.peak(), after.peak())) < 3.0);
            CHECK(toDb(held.peak()) > -20.0);
            CHECK(after.peak(tail) == 0.0);
            CHECK(denormals(held) + denormals(after) == 0);
            CHECK(rig->device->visuals.voices.load() == 0);
            CHECK(rig->allocations == 0);
        }
}

TEST_CASE("analog: the block size of the host does not change the sound") {
    for (const DeviceSpec& spec : analogDevices())
        for (const DevicePreset& preset : spec.presets) {
            INFO(spec.type << " \"" << preset.name << "\"");
            const auto play = [&](int block) {
                const auto rig = ready(spec.type, &preset);
                rig->chord(0.0107, 0.2, {45, 52, 61}, 90);
                rig->control(0.1, 1, 0.5);
                rig->bend(0.151, -0.5);
                rig->note(0.2131, 0.1, 64, 60);
                return rig->render(0.4, block);
            };
            const Audio reference = play(512);
            CHECK(reference.peak() > 0.01);
            const bool first = &preset == &spec.presets.front();
            for (const int block : first ? std::vector<int>{1, 7, 16, 441, 4096} : std::vector<int>{61}) {
                INFO("block size " << block);
                CHECK(firstDifference(play(block), reference) == -1);
            }
        }
}

TEST_CASE("analog: in tune within 3 cents over the keyboard and at every sample rate") {
    const auto deviation = [](const std::string& type, int pitch, double sampleRate) {
        const auto rig = ready(type, nullptr, sampleRate);
        const double hz = noteHz(pitch) * tune(*rig);
        rig->note(0.0, 10.0, pitch);
        // The highest notes of the built-in tone of the sampler are short.
        const double from = pitch < 36 ? 0.25 : pitch < 84 ? 0.1 : 0.02, length = pitch < 36 ? 0.6 : pitch < 72 ? 0.4 : pitch < 84 ? 0.15 : 0.12;
        const Audio audio = rig->render(from + length + 0.2);
        return centsBetween(frequencyNear(audio.mono(), sampleRate, hz, from, length), hz);
    };
    for (const std::string& type : kTypes) {
        for (int pitch = 21; pitch <= 108; pitch += 3) {
            INFO(type << " pitch " << pitch);
            CHECK(std::abs(deviation(type, pitch, 48000.0)) < 3.0);
        }
        for (const double rate : {22050.0, 44100.0, 88200.0, 192000.0})
            for (const int pitch : {33, 69, 93}) {
                INFO(type << " pitch " << pitch << " at " << rate << " Hz");
                CHECK(std::abs(deviation(type, pitch, rate)) < 3.0);
            }
    }
}

TEST_CASE("analog: louder keys sound louder") {
    for (const std::string& type : kTypes) {
        INFO(type);
        const auto level = [&](int velocity) {
            const auto rig = ready(type);
            rig->set("velocity", 100);
            rig->note(0.0, 1.0, 60, velocity);
            return rig->render(0.4).rms();
        };
        const double soft = level(20), middle = level(64), hard = level(127);
        CHECK(soft > 0.0);
        CHECK(middle > 2.0 * soft);
        CHECK(hard > 1.5 * middle);
    }
}

TEST_CASE("analog: pedal, all notes off, all sound off") {
    for (const std::string& type : kTypes) {
        INFO(type);
        {
            const auto rig = ready(type);
            const double tail = rig->device->tailSeconds() + 0.1;
            rig->control(0.0, 64, 1.0);
            rig->note(0.0, 0.1, 60);
            rig->control(0.6, 64, 0.0);
            const Audio held = rig->render(0.6), let = rig->render(tail + 0.2);
            CHECK(held.rms(0.5, 0.6) > 0.004);
            CHECK(let.peak(tail) == 0.0);
        }
        {
            const auto rig = ready(type);
            const double tail = rig->device->tailSeconds() + 0.1;
            for (const int pitch : {50, 60, 70}) rig->on(0.0, pitch);
            rig->event(0.3, Event::Type::allNotesOff);
            CHECK(rig->render(0.3).rms(0.2, 0.3) > 0.01);
            CHECK(rig->render(tail + 0.2).peak(tail) == 0.0);
        }
        {
            const auto rig = ready(type);
            for (const int pitch : {50, 60, 70}) rig->on(0.0, pitch);
            rig->event(0.3, Event::Type::allSoundOff);
            const Audio before = rig->render(0.3), after = rig->render(0.3);
            CHECK(before.rms(0.2, 0.3) > 0.01);
            CHECK(after.peak(0.0, 0.02) > 0.0);         // fades instead of clicking
            CHECK(after.peak(0.06) == 0.0);
            CHECK(rig->device->visuals.voices.load() == 0);
        }
    }
}

TEST_CASE("analog: the controllers for volume, expression and pan") {
    for (const std::string& type : kTypes) {
        INFO(type);
        const auto play = [&](int control, double value) {
            const auto rig = ready(type);
            rig->set("width", 0);
            if (control > 0) rig->control(0.0, control, value);
            rig->note(0.0, 1.0, 60);
            return rig->render(0.4);
        };
        const Audio plain = play(0, 0.0);
        const auto level = [](const std::vector<float>& x) {
            double sum = 0.0;
            for (const float v : x) sum += static_cast<double>(v) * v;
            return std::sqrt(sum / static_cast<double>(x.size()));
        };
        const double left = level(plain.left), right = level(plain.right);
        CHECK(left == Catch::Approx(right));
        CHECK(toDb(play(7, 0.5).rms() / plain.rms()) == Catch::Approx(-12.04).margin(0.2));
        CHECK(toDb(play(11, 0.5).rms() / plain.rms()) == Catch::Approx(-12.04).margin(0.2));
        CHECK(play(7, 0.0).peak(0.05) == 0.0);
        const Audio hardLeft = play(10, 0.0), centre = play(10, 64.0 / 127.0), hardRight = play(10, 1.0);
        CHECK(level(hardLeft.right) < 0.02 * left);
        CHECK(level(hardLeft.left) == Catch::Approx(left).epsilon(0.02));
        CHECK(level(centre.left) == Catch::Approx(left).epsilon(0.02));
        CHECK(level(hardRight.left) < 0.02 * right);
    }
}

TEST_CASE("analog: pitch wheel and modulation wheel") {
    for (const std::string& type : kTypes) {
        INFO(type);
        const auto rig = ready(type);
        const double hz = noteHz(69) * tune(*rig);
        rig->note(0.0, 10.0, 69);
        rig->bend(0.4, 1.0);
        rig->bend(0.8, -1.0);
        rig->bend(1.2, 0.0);
        rig->control(1.6, 1, 1.0);
        const std::vector<float> mono = rig->render(2.0).mono();
        const auto pitchAt = [&](double from, double expected) { return centsBetween(frequencyNear(mono, 48000, hz * std::exp2(expected / 12.0), from, 0.2), hz); };
        CHECK(pitchAt(0.15, 0.0) == Catch::Approx(0.0).margin(3.0));
        CHECK(pitchAt(0.55, 2.0) == Catch::Approx(200.0).margin(3.0));
        CHECK(pitchAt(0.95, -2.0) == Catch::Approx(-200.0).margin(3.0));
        CHECK(pitchAt(1.35, 0.0) == Catch::Approx(0.0).margin(3.0));
        // Vibrato: 5.4 Hz, so the pitch differs between moments that are half a swing apart.
        double low = 1.0e9, high = -1.0e9;
        for (double at = 1.62; at < 1.92; at += 0.02) {
            const double cents = centsBetween(frequencyNear(mono, 48000, hz, at, 0.03), hz);
            low = std::min(low, cents);
            high = std::max(high, cents);
        }
        CHECK(high - low > 20.0);
        CHECK(high - low < 120.0);
    }
}

TEST_CASE("analog: mono returns to the key that is still held, glide slides there") {
    for (const std::string& type : kTypes)
        for (const int mode : {1, 2}) {
            INFO(type << " mode " << mode);
            const auto rig = ready(type);
            const double out = tune(*rig);
            rig->set("mode", mode);
            rig->set("glide", 400);
            rig->on(0.0, 57);
            rig->on(0.6, 69);
            rig->off(1.4, 69);
            const Audio audio = rig->render(2.4);
            const auto semitones = [&](double at, double expected, double window) { return 57.0 + 0.01 * centsBetween(frequencyNear(audio.mono(), 48000, noteHz(expected) * out, at, window), noteHz(57) * out); };
            CHECK(semitones(0.3, 57, 0.2) == Catch::Approx(57.0).margin(0.03));
            CHECK(semitones(0.78, 63, 0.04) == Catch::Approx(63.0).margin(1.0));     // half way there
            CHECK(semitones(1.1, 69, 0.2) == Catch::Approx(69.0).margin(0.03));
            CHECK(semitones(1.58, 63, 0.04) == Catch::Approx(63.0).margin(1.0));
            CHECK(semitones(2.0, 57, 0.2) == Catch::Approx(57.0).margin(0.03));
            CHECK(rig->device->visuals.voices.load() == 1);
        }
}

TEST_CASE("analog: reset() starts everything anew") {
    for (const DeviceSpec& spec : analogDevices())
        for (const DevicePreset& preset : spec.presets) {
            INFO(spec.type << " \"" << preset.name << "\"");
            const auto rig = ready(spec.type, &preset);
            const auto play = [&] {
                rig->restart();
                rig->note(0.0, 0.1, 50);
                rig->control(0.05, 1, 0.8);
                rig->bend(0.05, 0.3);
                rig->chord(0.12, 1.0, {55, 62});
                return rig->render(0.25);
            };
            const Audio first = play();
            CHECK(first.peak() > 0.002);
            CHECK(firstDifference(play(), first) == -1);
            rig->device->reset();
            CHECK(rig->render(0.05).peak() == 0.0);
        }
}

TEST_CASE("analog: many short notes on few voices do not click") {
    // Compared with notes that have all the time in the world: no steeper than the loudest of them, plus what
    // the other notes add.
    for (const std::string& type : kTypes) {
        INFO(type);
        const auto set = [&](Rig& rig) {
            tune(rig);
            if (type == "poly") rig.set("osc1_wave", 3);
            if (type == "pluck") {
                rig.set("hardness", 0);
                rig.set("noise", 0);
            }
        };
        const auto alone = ready(type), crowded = ready(type);
        set(*alone);
        set(*crowded);
        crowded->set("voices", 3);
        alone->note(0.0, 0.5, 72, 110);
        for (int i = 0; i < 60; ++i) crowded->note(0.021 * i, 0.1, 60 + (5 * i) % 13, 110);
        const double one = alone->render(1.0).jump();
        const Audio all = crowded->render(1.6);
        CHECK(all.peak(0.3, 1.2) > 0.03);
        CHECK(all.jump() < 4.0 * one);
        CHECK(crowded->allocations == 0);
    }
}

TEST_CASE("analog: any knob can be turned at any time") {
    for (const std::string& type : kTypes)
        for (const unsigned seed : {1u, 2u, 3u}) {
            INFO(type << " seed " << seed);
            std::mt19937 random(seed);
            const auto unit = [&] { return static_cast<double>(random()) / 4294967296.0; };
            const auto rig = ready(type);
            double peak = 0.0;
            bool finite = true;
            for (int step = 0; step < 400; ++step) {
                for (int k = 0; k < 4; ++k) {
                    const ParamSpec& p = rig->spec.params[random() % rig->spec.params.size()];
                    if (p.id != "gain") rig->set(p.id, p.fromNormal(unit()));
                }
                if (unit() < 0.5) rig->note(rig->now(), 0.02 + 0.3 * unit(), static_cast<int>(128.0 * unit()), 1 + static_cast<int>(126.0 * unit()));
                if (unit() < 0.2) rig->bend(rig->now(), 2.0 * unit() - 1.0);
                if (unit() < 0.2) rig->control(rig->now(), 1, unit());
                const Audio audio = rig->render(0.01, 1 + static_cast<int>(200.0 * unit()));
                finite = finite && audio.finite();
                peak = std::max(peak, audio.peak());
            }
            CHECK(finite);
            CHECK(peak > 0.01);
            CHECK(toDb(peak) < 24.0);
            CHECK(rig->allocations == 0);
            rig->event(rig->now(), Event::Type::allSoundOff);
            CHECK(rig->render(0.5).peak(0.4) == 0.0);
        }
}

TEST_CASE("analog: each parameter at its limits") {
    for (const DeviceSpec& spec : analogDevices())
        for (const ParamSpec& p : spec.params)
            for (const double value : {p.min, p.max}) {
                if (p.id == "gain" && value == p.max) continue;
                INFO(spec.type << "." << p.id << " = " << value);
                const auto rig = ready(spec.type);
                rig->set(p.id, value);
                rig->chord(0.0, 0.1, {24, 60, 96, 127}, 127);
                const Audio audio = rig->render(0.2);
                CHECK(audio.finite());
                CHECK(toDb(audio.peak()) < 12.0);
                CHECK(denormals(audio) == 0);
                CHECK(rig->allocations == 0);
            }
}

TEST_CASE("analog: nonsense from outside does no harm") {
    for (const std::string& type : kTypes) {
        INFO(type);
        const auto rig = ready(type);
        const int count = static_cast<int>(rig->spec.params.size());
        for (int i = -1; i <= count; ++i)
            for (const float value : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(), 1.0e30f}) {
                if (i >= 0 && i < count && rig->spec.params[static_cast<std::size_t>(i)].id == "gain") continue;
                rig->device->setParam(i, value);
            }
        for (const ParamSpec& p : rig->spec.params) rig->set(p.id, p.def);
        rig->device->setParam(rig->spec.paramIndex("gain"), std::numeric_limits<float>::quiet_NaN());
        rig->off(0.0, 60);                                                  // never played
        rig->note(0.0, 0.0, 61);                                            // ends when it begins
        rig->event(0.0, Event::Type::noteOn, 255, 4.0);                     // not a MIDI note
        rig->event(0.0, Event::Type::control, 200, 9.0);
        rig->note(0.02, 0.2, 60);
        const Audio audio = rig->render(0.3);
        CHECK(audio.finite());
        CHECK(audio.peak() > 0.005);
        CHECK(toDb(audio.peak()) < 12.0);
        for (const Json& state : {Json(nullptr), Json(3), Json("text"), Json::array({1, 2}), Json::object()}) rig->state(state);
        CHECK(rig->render(0.1).finite());
    }
}

TEST_CASE("analog: the panel sees level, voices and waveform") {
    for (const std::string& type : kTypes) {
        INFO(type);
        const auto rig = ready(type);
        rig->chord(0.0, 0.5, {60, 64, 67});
        const Audio audio = rig->render(0.2, 9600);
        const DeviceVisuals& v = rig->device->visuals;
        CHECK(v.voices.load() == 3);
        CHECK(static_cast<double>(std::max(v.peakL.load(), v.peakR.load())) == Catch::Approx(audio.peak()));
        std::vector<float> scope(256);
        v.output.read(scope.data(), 256);
        const std::vector<float> mono = audio.mono();
        CHECK(std::equal(scope.begin(), scope.end(), mono.end() - 256));
    }
}
