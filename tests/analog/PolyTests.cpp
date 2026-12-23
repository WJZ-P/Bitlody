// The "poly" synth, measured against what its parameters promise.
#include "Measure.h"
#include "Rig.h"

#include <catch_amalgamated.hpp>

#include <functional>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

enum { saw, pulse, triangle, sine, supersaw };
enum { low, band, high, notch, ladder };

using Settings = std::vector<std::pair<std::string, double>>;

// One oscillator, open filter, no modulation: what is left is the raw wave. `changes` come on top.
struct Bare : Rig {
    explicit Bare(const Settings& changes = {}, double sampleRate = 48000.0) : Rig("poly", nullptr, sampleRate) {
        apply({{"osc_mix", 0}, {"osc2_fine", 0}, {"uni_phase", 0}, {"drift", 0}, {"cutoff", 20000}, {"resonance", 0}, {"filter_slope", 0}, {"filter_env", 0}, {"filter_key", 0}, {"filter_velocity", 0},
               {"attack", 0.5}, {"sustain", 100}, {"release", 5}, {"velocity", 0}, {"wheel_vibrato", 0}});
        apply(changes);
    }
    void apply(const Settings& settings) {
        for (const auto& [id, value] : settings) set(id, value);
    }
};

// A held note, long enough for spectra of 65536 frames.
std::vector<float> tone(const Settings& changes, int pitch, double seconds = 2.0) {
    Bare rig(changes);
    rig.on(0.0, pitch);
    return rig.render(seconds).mono();
}
// Largest difference between two sounds relative to the peak of the first.
double difference(const Audio& a, const Audio& b, double from = 0.0) {
    double most = 0.0;
    for (std::size_t i = a.index(from); i < a.left.size(); ++i) most = std::max({most, std::abs(static_cast<double>(a.left[i]) - b.left[i]), std::abs(static_cast<double>(a.right[i]) - b.right[i])});
    return most / a.peak();
}
// Mean power density between two frequencies in dB; only differences mean something.
double density(const std::vector<float>& x, double lowHz, double highHz) {
    constexpr std::size_t size = 4096;
    double sum = 0.0;
    int count = 0;
    for (std::size_t at = 0; at + size <= x.size(); at += size) {
        const auto m = spectrum(x, at, size);
        for (std::size_t i = 0; i < m.size(); ++i)
            if (const double hz = static_cast<double>(i) * 48000.0 / size; hz >= lowHz && hz <= highHz) {
                sum += m[i] * m[i];
                ++count;
            }
    }
    return 10.0 * std::log10(sum / count);
}

}  // namespace

// ------------------------------------------------------------------------------------- oscillators
TEST_CASE("poly: the raw waves are in tune and do not alias") {
    for (const int wave : {saw, pulse, triangle, sine})
        for (const int pitch : {24, 60, 84, 96, 103, 108}) {
            INFO("wave " << wave << " pitch " << pitch);
            const auto mono = tone({{"osc1_wave", wave}}, pitch, 2.4);
            const double hz = noteHz(pitch);
            CHECK(std::abs(centsBetween(frequencyNear(mono, 48000, hz, 1.0, 1.0), hz)) < 0.1);
            CHECK(worstAlias(mono, 48000, hz, 20, 20000) < -85.0);
        }
}

TEST_CASE("poly: the waves have the harmonics of their shapes") {
    const double hz = noteHz(48);
    const auto harmonics = [&](const Settings& s, const std::function<double(int)>& expected) {
        const auto mono = tone(s, 48, 1.0);
        const double first = amplitudeAt(mono, 48000, hz, 0.3, 0.6) / std::abs(expected(1));
        for (int k = 1; k <= 12; ++k) {
            INFO("harmonic " << k);
            CHECK(amplitudeAt(mono, 48000, k * hz, 0.3, 0.6) / first == Catch::Approx(std::abs(expected(k))).margin(0.002));
        }
    };
    const auto pulseOf = [](double width) { return [=](int k) { return std::sin(std::numbers::pi * k * width) / k; }; };
    harmonics({{"osc1_wave", saw}}, [](int k) { return 1.0 / k; });
    harmonics({{"osc1_wave", triangle}}, [](int k) { return k % 2 == 0 ? 0.0 : 1.0 / (k * k); });
    harmonics({{"osc1_wave", sine}}, [](int k) { return k == 1 ? 1.0 : 0.0; });
    harmonics({{"osc1_wave", pulse}, {"osc1_shape", 50}}, pulseOf(0.5));
    harmonics({{"osc1_wave", pulse}, {"osc1_shape", 20}}, pulseOf(0.2));
    // A width that is modulated to the same place: 40 % and half of 60 % of the wheel.
    Bare rig({{"osc1_wave", pulse}, {"osc1_shape", 40}, {"mod1_source", 2}, {"mod1_target", 5}, {"mod1_amount", 60}});
    rig.control(0.0, 1, 1.0);
    rig.on(0.0, 48);
    const auto mono = rig.render(1.0).mono();
    CHECK(amplitudeAt(mono, 48000, 2 * hz, 0.3, 0.6) / amplitudeAt(mono, 48000, hz, 0.3, 0.6) == Catch::Approx(std::abs(pulseOf(0.7)(2) / pulseOf(0.7)(1))).margin(0.002));
}

TEST_CASE("poly: unison and supersaw have their partials where the detune puts them") {
    const double hz = noteHz(69);
    {
        const auto mono = tone({{"osc1_wave", sine}, {"unison", 2}, {"uni_detune", 30}}, 69, 3.0);
        const double sharp = amplitudeAt(mono, 48000, hz * std::exp2(30.0 / 1200.0), 0.5, 2.4), flat = amplitudeAt(mono, 48000, hz * std::exp2(-30.0 / 1200.0), 0.5, 2.4);
        CHECK(sharp == Catch::Approx(flat).epsilon(0.01));
        CHECK(amplitudeAt(mono, 48000, hz, 0.5, 2.4) < 0.01 * sharp);
    }
    {
        const auto mono = tone({{"osc1_wave", supersaw}, {"osc1_shape", 100}}, 69, 3.0);
        for (const double ratio : {0.88998, 0.93712, 1.0, 1.06217, 1.10745}) {
            INFO("partial at " << ratio);
            CHECK(amplitudeAt(mono, 48000, hz * ratio, 0.5, 2.4) > 0.01);
        }
        for (const double ratio : {0.86, 0.91, 1.03, 1.085, 1.15}) {
            INFO("nothing at " << ratio);
            CHECK(amplitudeAt(mono, 48000, hz * ratio, 0.5, 2.4) < 0.0005);
        }
    }
    // More copies make a sound wide, not loud.
    const auto level = [](const Settings& s) {
        Bare rig(s);
        rig.on(0.0, 57);
        return rig.render(2.0).rms(0.2);
    };
    const double one = level({});
    CHECK(std::abs(toDb(level({{"unison", 7}, {"uni_phase", 100}}) / one)) < 2.0);
    CHECK(std::abs(toDb(level({{"osc1_wave", supersaw}, {"uni_phase", 100}}) / one)) < 2.0);
    CHECK(std::abs(toDb(level({{"osc1_wave", supersaw}, {"unison", 7}, {"uni_phase", 100}}) / one)) < 2.0);
}

TEST_CASE("poly: unison spreads over the stereo field, without spread it is mono") {
    const auto play = [](double spread) {
        Bare rig({{"unison", 5}, {"uni_spread", spread}, {"uni_phase", 100}});
        rig.on(0.0, 57);
        return rig.render(1.0);
    };
    const Audio wide = play(100), mono = play(0);
    CHECK(mono.left == mono.right);
    double both = 0.0, left = 0.0, right = 0.0;
    for (std::size_t i = 0; i < wide.left.size(); ++i) {
        both += static_cast<double>(wide.left[i]) * wide.right[i];
        left += static_cast<double>(wide.left[i]) * wide.left[i];
        right += static_cast<double>(wide.right[i]) * wide.right[i];
    }
    CHECK(both / std::sqrt(left * right) < 0.8);        // correlation of the sides
    CHECK(std::abs(10.0 * std::log10(left / right)) < 1.5);
}

TEST_CASE("poly: hard sync repeats with oscillator 1 and does not alias") {
    for (const int pitch : {40, 64, 88})
        for (const double interval : {3.0, 7.0, 11.4}) {
            INFO("pitch " << pitch << ", oscillator 2 " << interval << " semitones up");
            const auto mono = tone({{"osc_mix", 100}, {"osc2_sync", 1}, {"osc2_semi", std::floor(interval)}, {"osc2_fine", 100.0 * (interval - std::floor(interval))}}, pitch, 2.4);
            CHECK(std::abs(centsBetween(frequencyNear(mono, 48000, noteHz(pitch), 1.0, 1.0), noteHz(pitch))) < 0.1);
            CHECK(worstAlias(mono, 48000, noteHz(pitch), 20, 20000) < -65.0);
        }
    // In unison both start together anyway, and at 7 semitones without sync the two are not in one series.
    CHECK(worstAlias(tone({{"osc_mix", 100}, {"osc2_sync", 1}}, 60, 2.4), 48000, noteHz(60), 20, 20000) < -80.0);
    CHECK(worstAlias(tone({{"osc_mix", 100}, {"osc2_semi", 7}}, 60, 2.4), 48000, noteHz(60), 20, 20000) > -10.0);
}

TEST_CASE("poly: ring modulation makes sum and difference tones") {
    const auto mono = tone({{"osc1_wave", sine}, {"osc2_wave", sine}, {"osc2_semi", 7}, {"osc_level", 0}, {"ring_mod", 100}}, 69, 1.0);
    const double a = noteHz(69), b = noteHz(76), sum = amplitudeAt(mono, 48000, a + b, 0.3, 0.6);
    CHECK(sum > 0.02);
    CHECK(amplitudeAt(mono, 48000, b - a, 0.3, 0.6) == Catch::Approx(sum).epsilon(0.01));
    CHECK(amplitudeAt(mono, 48000, a, 0.3, 0.6) < 0.001 * sum);
    CHECK(amplitudeAt(mono, 48000, b, 0.3, 0.6) < 0.001 * sum);
}

TEST_CASE("poly: the sub oscillator sounds one or two octaves down") {
    for (const int octave : {0, 1}) {
        const double hz = noteHz(60 - 12 * (octave + 1));
        const auto soft = tone({{"osc_level", 0}, {"sub_level", 100}, {"sub_octave", octave}}, 60, 1.0);
        const auto square = tone({{"osc_level", 0}, {"sub_level", 100}, {"sub_octave", octave}, {"sub_wave", 2}}, 60, 1.0);
        INFO("octave " << octave);
        CHECK(amplitudeAt(soft, 48000, hz, 0.3, 0.6) > 0.05);
        CHECK(amplitudeAt(soft, 48000, 3 * hz, 0.3, 0.6) < 1.0e-4);
        CHECK(amplitudeAt(square, 48000, 3 * hz, 0.3, 0.6) / amplitudeAt(square, 48000, hz, 0.3, 0.6) == Catch::Approx(1.0 / 3.0).epsilon(0.02));
    }
}

TEST_CASE("poly: noise is white in the middle, dark and bright at the sides") {
    const auto noise = [](double color) { return tone({{"osc_level", 0}, {"noise_level", 100}, {"noise_color", color}, {"uni_spread", 0}}, 60, 3.0); };
    const auto tilt = [](const std::vector<float>& x) { return density(x, 6000, 12000) - density(x, 60, 300); };
    const auto white = noise(0);
    CHECK(std::abs(tilt(white)) < 1.0);
    CHECK(tilt(noise(-50)) < -14.0);
    CHECK(tilt(noise(60)) > 10.0);
    // The middle of the knob is not a special place.
    for (const double color : {-1.0, 1.0}) CHECK(std::abs(density(noise(color), 200, 10000) - density(white, 200, 10000)) < 1.0);
}

// ------------------------------------------------------------------------------------------ filter
TEST_CASE("poly: filters follow the curves of their type and slope") {
    static constexpr double corner = 1000.0;
    const auto gain = [](Settings s, int pitch) {
        const Settings same = s;
        s.insert(s.end(), {{"osc1_wave", sine}, {"cutoff", corner}, {"osc_level", 5}});       // soft, so that the ladder stays linear
        Bare rig(s), open({{"osc1_wave", sine}, {"osc_level", 5}, {"filter_type", high}, {"cutoff", 20}, {"filter_slope", 0}});
        rig.on(0.0, pitch);
        open.on(0.0, pitch);
        return toDb(amplitudeAt(rig.render(0.7).mono(), 48000, noteHz(pitch), 0.2, 0.4) / amplitudeAt(open.render(0.7).mono(), 48000, noteHz(pitch), 0.2, 0.4));
    };
    const auto db = [](double power) { return -10.0 * std::log10(power); };
    for (const int pitch : {47, 59, 71, 83, 95, 107}) {     // 123 Hz to 4 kHz
        const auto warped = [](double hz) { return std::tan(std::numbers::pi * hz / 48000.0); };        // as every digital filter of this kind
        const double x = warped(noteHz(pitch)) / warped(corner), xx = x * x;
        INFO("sine at " << noteHz(pitch) << " Hz, x = " << x);
        CHECK(gain({{"filter_type", low}, {"filter_slope", 0}}, pitch) == Catch::Approx(db(1.0 + std::pow(x, 4))).margin(0.1));
        CHECK(gain({{"filter_type", low}, {"filter_slope", 1}}, pitch) == Catch::Approx(db(1.0 + std::pow(x, 8))).margin(0.1));
        CHECK(gain({{"filter_type", high}, {"filter_slope", 0}}, pitch) == Catch::Approx(db(1.0 + std::pow(x, -4))).margin(0.1));
        CHECK(gain({{"filter_type", high}, {"filter_slope", 1}}, pitch) == Catch::Approx(db(1.0 + std::pow(x, -8))).margin(0.1));
        CHECK(gain({{"filter_type", ladder}, {"filter_slope", 0}}, pitch) == Catch::Approx(db(std::pow(1.0 + xx, 2))).margin(0.3));
        CHECK(gain({{"filter_type", ladder}, {"filter_slope", 1}}, pitch) == Catch::Approx(db(std::pow(1.0 + xx, 4))).margin(0.3));
        // Band and notch add up to the original signal in power, whatever their width is.
        const double inBand = gain({{"filter_type", band}, {"filter_slope", 0}}, pitch), aroundIt = gain({{"filter_type", notch}, {"filter_slope", 0}}, pitch);
        const double k = std::sqrt(2.0), inside = k * k * xx / (std::pow(1.0 - xx, 2) + k * k * xx);
        CHECK(aroundIt == Catch::Approx(10.0 * std::log10(1.0 - inside)).margin(0.1));
        CHECK(inBand == Catch::Approx(10.0 * std::log10(inside / k)).margin(0.1));
    }
}

TEST_CASE("poly: resonance raises the cutoff frequency without getting out of hand") {
    for (const int type : {low, band, high, ladder}) {
        INFO("filter " << type);
        const auto partial = [&](double resonance) {
            const auto mono = tone({{"osc1_wave", saw}, {"filter_type", type}, {"filter_slope", 1}, {"cutoff", 6.0 * noteHz(48)}, {"resonance", resonance}, {"osc_level", 20}}, 48, 1.0);
            return std::pair(amplitudeAt(mono, 48000, 6.0 * noteHz(48), 0.3, 0.6), amplitudeAt(mono, 48000, 2.0 * noteHz(48), 0.3, 0.6));
        };
        const auto [flat, flatSecond] = partial(0);
        const auto [sharp, sharpSecond] = partial(90);
        CHECK(sharp / sharpSecond > 3.0 * flat / flatSecond);
        for (const double drive : {0.0, 100.0}) {
            Bare rig({{"filter_type", type}, {"filter_slope", 1}, {"cutoff", noteHz(60)}, {"resonance", 100}, {"drive", drive}});
            rig.on(0.0, 48, 127);
            CHECK(toDb(rig.render(1.0).peak()) < 3.0);
        }
    }
}

TEST_CASE("poly: the ladder whistles in tune at full resonance") {
    for (const double cutoff : {200.0, 440.0, 2000.0, 10000.0}) {
        INFO("cutoff " << cutoff);
        const auto mono = tone({{"filter_type", ladder}, {"filter_slope", 1}, {"resonance", 100}, {"cutoff", cutoff}, {"osc_level", 0}, {"noise_level", 2}}, 60, 2.5);
        CHECK(std::abs(centsBetween(frequencyNear(mono, 48000, cutoff, 1.0, 1.0), cutoff)) < 15.0);
        const double level = toDb(amplitudeAt(mono, 48000, frequencyNear(mono, 48000, cutoff, 1.0, 1.0), 1.0, 1.0));
        CHECK(level > -45.0);
        CHECK(level < -20.0);
    }
}

TEST_CASE("poly: drive adds harmonics, not aliasing") {
    for (const int type : {low, ladder}) {
        INFO("filter " << type);
        const auto driven = [&](int pitch, int wave, double drive) { return tone({{"osc1_wave", wave}, {"filter_type", type}, {"filter_slope", 1}, {"drive", drive}}, pitch, 1.6); };
        const auto third = [&](double drive) {
            const auto mono = driven(48, sine, drive);
            return amplitudeAt(mono, 48000, 3 * noteHz(48), 0.3, 0.6) / amplitudeAt(mono, 48000, noteHz(48), 0.3, 0.6);
        };
        CHECK(third(0) < 0.03);                             // the ladder is never quite clean
        CHECK(third(40) > 0.03);
        CHECK(third(100) > 0.2);
        CHECK(worstAlias(driven(72, saw, 100), 48000, noteHz(72), 20, 16000) < -62.0);
        CHECK(worstAlias(driven(84, saw, 100), 48000, noteHz(84), 20, 16000) < -58.0);
        CHECK(worstAlias(driven(96, saw, 100), 48000, noteHz(96), 20, 16000) < -48.0);
    }
}

TEST_CASE("poly: cutoff follows keys, velocity and envelope by the amounts that the knobs say") {
    // What the panel shows is what the voice uses: values[3] is the cutoff of the newest note, values[2] its envelope.
    const auto cutoff = [](const Settings& s, int pitch, int velocity) {
        Bare rig({{"cutoff", 1000}, {"filter_attack", 0.5}, {"filter_sustain", 100}});
        rig.apply(s);
        rig.on(0.0, pitch, velocity);
        rig.render(0.2);
        return static_cast<double>(rig.device->visuals.values[3].load());
    };
    const auto semitones = [](double n) { return Catch::Approx(1000.0 * std::exp2(n / 12.0)).epsilon(0.001); };
    CHECK(cutoff({}, 84, 127) == semitones(0));
    CHECK(cutoff({{"filter_key", 100}}, 84, 127) == semitones(24));
    CHECK(cutoff({{"filter_key", 50}}, 36, 127) == semitones(-12));
    CHECK(cutoff({{"filter_env", 30}}, 60, 127) == semitones(30));
    CHECK(cutoff({{"filter_env", -30}}, 60, 127) == semitones(-30));
    CHECK(cutoff({{"filter_velocity", 100}}, 60, 127) == semitones(0));
    CHECK(cutoff({{"filter_velocity", 100}}, 60, 1) == semitones(-48.0 * 126.0 / 127.0));
    CHECK(cutoff({{"filter_velocity", 50}}, 60, 64) == semitones(-24.0 * 63.0 / 127.0));

    Bare rig({{"filter_decay", 20000}, {"filter_sustain", 0}});
    rig.on(0.0, 60);
    rig.render(0.1);
    CHECK(rig.device->visuals.values[2].load() > 0.8f);
    rig.on(0.1, 72);        // the second voice is the newest one, whatever its number is
    rig.renderFrames(16);
    CHECK(rig.device->visuals.values[2].load() < 0.5f);
}

// --------------------------------------------------------------------------------------- envelopes
TEST_CASE("poly: envelope times mean what they say") {
    const auto level = [](const Audio& a, double at) { return toDb(a.rms(at - 0.01, at + 0.01)); };
    Bare rig({{"osc1_wave", sine}, {"attack", 300}, {"decay", 1000}, {"sustain", 0}});
    rig.on(0.0, 81);
    const Audio fall = rig.render(1.4);
    const double top = level(fall, 0.31);
    CHECK(level(fall, 0.15) - top == Catch::Approx(-2.6).margin(0.5));      // still on the way up
    CHECK(level(fall, 0.05) < level(fall, 0.1) - 4.0);
    CHECK(level(fall, 0.3 + 0.25) - top == Catch::Approx(-20.0).margin(1.5));       // 80 dB per second
    CHECK(level(fall, 0.3 + 0.75) - top == Catch::Approx(-60.0).margin(1.5));
    CHECK(fall.peak(0.3 + 1.02) == 0.0);

    Bare held({{"osc1_wave", sine}, {"decay", 200}, {"sustain", 50}, {"release", 400}});
    held.note(0.0, 0.5, 81);
    const Audio audio = held.render(1.0);
    CHECK(audio.rms(0.3, 0.5) / audio.rms(0.0005, 0.003) == Catch::Approx(0.5).margin(0.05));
    CHECK(level(audio, 0.7) - level(audio, 0.48) == Catch::Approx(-40.0).margin(1.5));
    CHECK(audio.peak(0.5 + 0.41) == 0.0);
}

TEST_CASE("poly: mono starts the envelope with every note, legato only after a gap") {
    const auto second = [](int mode, double gap) {
        Bare rig({{"osc1_wave", sine}, {"decay", 700}, {"sustain", 0}, {"mode", mode}});
        rig.note(0.0, 0.4 - gap, 69);
        rig.note(0.4, 0.3, 74);
        const Audio audio = rig.render(0.7);
        CHECK(std::abs(centsBetween(frequencyNear(audio.mono(), 48000, noteHz(74), 0.42, 0.1), noteHz(74))) < 3.0);
        return toDb(audio.rms(0.41, 0.45) / audio.rms(0.01, 0.05));
    };
    CHECK(second(1, -0.1) > -1.0);
    CHECK(second(2, -0.1) < -35.0);
    CHECK(second(2, 0.1) > -1.0);
}

// ------------------------------------------------------------------------------------------- LFOs
TEST_CASE("poly: LFOs run at the rate or note value that is set") {
    // A sine LFO that turns the volume up and down leaves two sidebands of half the level at its own distance.
    const auto sidebands = [](const Settings& s, double bpm, double expected) {
        Bare rig({{"osc1_wave", sine}, {"lfo1_target", 8}, {"lfo1_amount", 100}});
        rig.apply(s);
        rig.info.bpm = bpm;
        rig.on(0.0, 81);
        const auto mono = rig.render(4.5).mono();
        const double middle = amplitudeAt(mono, 48000, noteHz(81), 0.4, 4.0);
        return std::pair(amplitudeAt(mono, 48000, noteHz(81) + expected, 0.4, 4.0) / middle, amplitudeAt(mono, 48000, noteHz(81) - expected, 0.4, 4.0) / middle);
    };
    const auto check = [&](const Settings& s, double bpm, double expected) {
        INFO(expected << " Hz");
        const auto [upper, lower] = sidebands(s, bpm, expected);
        CHECK(upper == Catch::Approx(0.5).margin(0.02));
        CHECK(lower == Catch::Approx(0.5).margin(0.02));
    };
    check({{"lfo1_rate", 3}}, 120, 3.0);
    check({{"lfo1_rate", 11.5}}, 120, 11.5);
    check({{"lfo1_sync", 1}, {"lfo1_beats", 10}}, 150, 5.0);        // 1/8 at 150 bpm
    check({{"lfo1_sync", 1}, {"lfo1_beats", 8}}, 100, 2.5);         // 1/4T at 100 bpm
    check({{"lfo1_sync", 1}, {"lfo1_beats", 10}, {"lfo1_retrigger", 1}}, 150, 5.0);
}

TEST_CASE("poly: a synchronised LFO keeps to the song position") {
    Bare rig({{"osc1_wave", sine}, {"lfo1_target", 8}, {"lfo1_amount", 100}, {"lfo1_shape", 4}, {"lfo1_sync", 1}, {"lfo1_beats", 7}});      // square, a quarter note
    rig.info.playing = true;
    rig.info.beat = 17.25;
    rig.on(0.0, 81);
    const Audio audio = rig.render(1.0);        // half a second per beat: on until 17.5, off until 18, on until 18.5
    CHECK(audio.rms(0.02, 0.11) > 0.05);
    CHECK(audio.rms(0.15, 0.36) < 0.001);
    CHECK(audio.rms(0.39, 0.61) > 0.05);
    CHECK(audio.rms(0.65, 0.86) < 0.001);
}

TEST_CASE("poly: LFO fade-in and retrigger") {
    const auto depth = [](const Audio& a, double at) {      // of the 10 Hz tremolo, within a tenth of a second
        double least = 1.0, most = 0.0;
        for (double t = at; t < at + 0.1; t += 0.005) {
            least = std::min(least, a.rms(t, t + 0.005));
            most = std::max(most, a.rms(t, t + 0.005));
        }
        return 1.0 - least / most;
    };
    Bare fading({{"osc1_wave", sine}, {"lfo1_target", 10}, {"lfo1_amount", 0}, {"lfo2_target", 9}, {"lfo2_amount", 100}, {"lfo2_rate", 10}, {"lfo2_fade", 1000}});
    fading.on(0.0, 81);
    Audio left = fading.render(1.6);
    left.right = left.left;                                 // the LFO moves the sound from side to side
    CHECK(depth(left, 0.02) < 0.15);
    CHECK(depth(left, 0.5) > 0.3);
    CHECK(depth(left, 1.3) > 0.9);

    const auto repeats = [](int retrigger) {
        Bare rig({{"lfo1_amount", 30}, {"lfo1_rate", 3.3}, {"lfo1_retrigger", retrigger}});
        rig.note(0.0, 0.2, 60);
        rig.note(0.5123, 0.2, 60);
        const Audio audio = rig.render(0.8);
        const std::size_t second = audio.index(0.5123);
        return std::equal(audio.left.begin(), audio.left.begin() + 9000, audio.left.begin() + static_cast<std::ptrdiff_t>(second));
    };
    CHECK(repeats(1));
    CHECK_FALSE(repeats(0));
}

// ------------------------------------------------------------------------------------- modulation
TEST_CASE("poly: a modulation slot moves its target like the knob itself") {
    struct Route { const char* what; int target; double amount; Settings patch, knob; };
    const std::vector<Route> routes = {
        {"pitch", 1, 50, {}, {{"osc1_semi", 6}}},
        {"osc 2 pitch", 2, 50, {{"osc_mix", 100}}, {{"osc2_octave", 1}}},
        {"cutoff", 3, 20, {{"cutoff", 800}}, {{"cutoff", 1600}}},
        {"resonance", 4, 30, {{"cutoff", 800}, {"resonance", 20}}, {{"resonance", 50}}},
        {"width", 5, 40, {{"osc1_wave", pulse}}, {{"osc1_shape", 70}}},
        {"mix", 6, 35, {{"osc_mix", 25}, {"osc2_semi", 7}}, {{"osc_mix", 60}}},
        {"noise", 7, 40, {{"noise_level", 10}}, {{"noise_level", 50}}},
        {"detune", 10, 25, {{"unison", 4}, {"uni_detune", 10}}, {{"uni_detune", 35}}},
        {"LFO 1 amount", 11, 30, {{"lfo1_amount", 10}}, {{"lfo1_amount", 40}}},
        {"LFO 2 amount", 12, -30, {{"cutoff", 800}, {"lfo2_amount", 10}, {"lfo2_rate", 6}}, {{"lfo2_amount", -20}}},
    };
    for (const Route& r : routes)
        for (int slot = 1; slot <= 4; ++slot) {
            INFO(r.what << " in slot " << slot);
            const std::string id = "mod" + std::to_string(slot);
            Bare moved(r.patch), turned(r.patch), still(r.patch);
            moved.apply({{id + "_source", 2}, {id + "_target", r.target}, {id + "_amount", r.amount}});
            turned.apply(r.knob);
            for (Rig* rig : {static_cast<Rig*>(&moved), static_cast<Rig*>(&turned), static_cast<Rig*>(&still)}) {
                rig->control(0.0, 1, 1.0);
                rig->on(0.0, 57);
            }
            const Audio a = moved.render(0.3), b = turned.render(0.3);
            CHECK(difference(b, a) < 0.003);
            CHECK(difference(still.render(0.3), a) > 0.03);
        }
}

TEST_CASE("poly: every modulation source arrives with its full range") {
    // Two octaves of cutoff for a value of 1: the panel tells how far it went.
    const auto octaves = [](int source, const std::function<void(Rig&)>& play) {
        Bare rig({{"cutoff", 1000}, {"mod1_source", source}, {"mod1_target", 3}, {"mod1_amount", 40}, {"bend_range", 0}, {"filter_sustain", 100}, {"filter_attack", 0.5}, {"lfo1_rate", 0.02}, {"lfo1_shape", 4}, {"lfo2_shape", 4}, {"lfo2_rate", 0.02}});
        play(rig);
        rig.render(0.2);
        return std::log2(static_cast<double>(rig.device->visuals.values[3].load()) / 1000.0) / 2.0;
    };
    const auto key = [](int pitch, int velocity) { return [=](Rig& r) { r.on(0.0, pitch, velocity); }; };
    CHECK(octaves(1, key(60, 127)) == Catch::Approx(1.0).margin(0.001));
    CHECK(octaves(1, key(60, 1)) == Catch::Approx(1.0 / 127.0).margin(0.001));
    CHECK(octaves(2, [](Rig& r) { r.control(0.0, 1, 0.5); r.on(0.0, 60); }) == Catch::Approx(0.5).margin(0.001));
    CHECK(octaves(3, [](Rig& r) { r.event(0.0, Event::Type::pressure, 0, 0.75); r.on(0.0, 60); }) == Catch::Approx(0.75).margin(0.001));
    CHECK(octaves(4, key(120, 100)) == Catch::Approx(1.0).margin(0.001));
    CHECK(octaves(4, key(30, 100)) == Catch::Approx(-0.5).margin(0.001));
    CHECK(octaves(5, key(60, 100)) == Catch::Approx(1.0).margin(0.001));
    CHECK(octaves(6, key(60, 100)) == Catch::Approx(1.0).margin(0.001));
    CHECK(octaves(7, key(60, 100)) == Catch::Approx(1.0).margin(0.001));
    CHECK(octaves(8, key(60, 100)) == Catch::Approx(1.0).margin(0.001));
    CHECK(octaves(10, [](Rig& r) { r.bend(0.0, -1.0); r.on(0.0, 60); }) == Catch::Approx(-1.0).margin(0.001));

    // Random: another value for each note, anywhere between -1 and 1.
    Bare rig({{"cutoff", 1000}, {"mod1_source", 9}, {"mod1_target", 3}, {"mod1_amount", 40}});
    double least = 1.0, most = -1.0, sum = 0.0;
    for (int i = 0; i < 40; ++i) {
        rig.note(rig.now(), 0.01, 60);
        rig.renderFrames(160);
        const double value = std::log2(static_cast<double>(rig.device->visuals.values[3].load()) / 1000.0) / 2.0;
        least = std::min(least, value);
        most = std::max(most, value);
        sum += value;
        rig.render(0.03);
    }
    CHECK(least >= -1.0);
    CHECK(least < -0.7);
    CHECK(most <= 1.0);
    CHECK(most > 0.7);
    CHECK(std::abs(sum / 40.0) < 0.3);
}

TEST_CASE("poly: amp and pan as targets") {
    const auto play = [](double target, double amount) {
        Bare rig({{"osc1_wave", sine}, {"mod1_source", 2}, {"mod1_target", target}, {"mod1_amount", amount}});
        rig.control(0.0, 1, 1.0);
        rig.on(0.0, 69);
        return rig.render(0.3);
    };
    const Audio plain = play(8, 0);
    CHECK(toDb(play(8, 100).rms() / plain.rms()) == Catch::Approx(0.0).margin(0.01));        // only ever turns down
    CHECK(toDb(play(8, -50).rms() / plain.rms()) == Catch::Approx(-6.02).margin(0.05));
    CHECK(play(8, -100).peak() < 1.0e-5);
    const Audio right = play(9, 100), left = play(9, -100);
    CHECK(*std::max_element(right.left.begin(), right.left.end()) < 1.0e-5);
    CHECK(*std::max_element(left.right.begin(), left.right.end()) < 1.0e-5);
    CHECK(right.rms() == Catch::Approx(plain.rms()).epsilon(0.001));
    // Low notes on the left, high ones on the right, from the position of the key.
    Bare rig({{"mod1_source", 4}, {"mod1_target", 9}, {"mod1_amount", 100}});
    rig.note(0.0, 0.1, 36);
    rig.note(0.2, 0.1, 84);
    const Audio keys = rig.render(0.3);
    const auto balance = [&](double from) {
        double l = 0.0, r = 0.0;
        for (std::size_t i = keys.index(from); i < keys.index(from + 0.09); ++i) {
            l += std::abs(keys.left[i]);
            r += std::abs(keys.right[i]);
        }
        return r / l;
    };
    CHECK(balance(0.0) < 0.6);
    CHECK(balance(0.2) > 1.6);
}

// ------------------------------------------------------------------------------------- character
TEST_CASE("poly: without drift and random phases all notes are the same, with them no two") {
    const auto same = [](const Settings& s) {
        Bare rig({{"osc_mix", 50}, {"osc2_semi", 7}});
        rig.apply(s);
        rig.note(0.0, 0.1, 60);
        rig.note(0.3, 0.1, 60);
        const Audio audio = rig.render(0.5);
        return std::equal(audio.left.begin(), audio.left.begin() + 5000, audio.left.begin() + static_cast<std::ptrdiff_t>(audio.index(0.3)));
    };
    CHECK(same({}));
    CHECK_FALSE(same({{"uni_phase", 100}}));
    CHECK_FALSE(same({{"drift", 100}}));

    // Drift stays a matter of a few cents.
    Bare rig({{"drift", 100}, {"osc1_wave", sine}});
    rig.on(0.0, 69);
    const auto mono = rig.render(6.0).mono();
    double least = 1.0e9, most = -1.0e9;
    for (double at = 0.1; at < 5.5; at += 0.2) {
        const double cents = centsBetween(frequencyNear(mono, 48000, 440.0, at, 0.2), 440.0);
        least = std::min(least, cents);
        most = std::max(most, cents);
    }
    CHECK(most - least > 0.5);
    CHECK(std::max(std::abs(least), std::abs(most)) < 7.5);
}

TEST_CASE("poly: choices can be changed under a sounding note without a click") {
    const std::vector<std::pair<std::string, std::vector<double>>> changes = {
        {"osc1_wave", {3, 0, 4, 1, 2}}, {"osc2_wave", {1, 2, 0}}, {"osc2_sync", {1, 0}}, {"unison", {7, 2, 1}}, {"filter_type", {4, 1, 2, 3, 0}}, {"filter_slope", {0, 1}}, {"sub_wave", {2, 1, 0}}, {"sub_octave", {1, 0}},
        {"uni_spread", {100, 0, 60}}, {"drive", {60, 0}}, {"ring_mod", {50, 0}}, {"noise_level", {1, 0}}, {"osc1_octave", {1, 0}}, {"osc_mix", {100, 0, 50}}};
    for (const auto& [id, values] : changes) {
        INFO(id);
        // Dark tones move slowly, so that every step in them stands out.
        Bare rig({{"osc1_wave", triangle}, {"osc_mix", 50}, {"sub_level", 40}, {"cutoff", 300}, {"filter_slope", 1}});
        rig.on(0.0, 45);
        double natural = rig.render(0.2).jump(0.05), steepest = 0.0;
        for (const double value : values) {
            rig.set(id, value);
            const Audio change = rig.render(0.1), after = rig.render(0.2);
            natural = std::max(natural, after.jump());
            steepest = std::max(steepest, change.jump());
        }
        CHECK(steepest < 1.6 * natural + 1.0e-4);
        CHECK(rig.allocations == 0);
    }
}
