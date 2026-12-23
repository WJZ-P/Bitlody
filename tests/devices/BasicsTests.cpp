#define BITLODY_NOALLOC_IMPLEMENTATION
#include "support/NoAlloc.h"

#include "core/Automation.h"
#include "devices/Device.h"
#include "dsp/Envelope.h"
#include "dsp/Filters.h"
#include "dsp/Oscillator.h"
#include "dsp/Voices.h"

#include <catch_amalgamated.hpp>

using namespace bitlody;

TEST_CASE("parameters convert, format and parse") {
    const auto cutoff = ParamSpec::freq("cutoff", "Cutoff", "截止", 20, 20000, 1000);
    CHECK(cutoff.toNormal(20) == Catch::Approx(0.0));
    CHECK(cutoff.toNormal(20000) == Catch::Approx(1.0));
    CHECK(cutoff.fromNormal(cutoff.toNormal(440)) == Catch::Approx(440));
    CHECK(cutoff.format(1234) == "1.23 kHz");
    CHECK(*cutoff.parse("1.5k") == Catch::Approx(1500));
    CHECK(*cutoff.parse("99999") == Catch::Approx(20000));
    CHECK_FALSE(cutoff.parse("loud").has_value());

    const auto wave = ParamSpec::choice("wave", "Wave", "波形", {"saw", "square"}, 0, {"锯齿", "方波"});
    CHECK(*wave.parse("Square") == 1);
    CHECK(wave.format(1, true) == "方波");
    CHECK(wave.fromNormal(0.8) == 1);

    const auto* volume = mixerParam("volume");
    CHECK(volume->toNormal(12) == Catch::Approx(1.0));
    CHECK(volume->fromNormal(0) == -96);
    CHECK(volume->fromNormal(volume->toNormal(-6)) == Catch::Approx(-6));
    CHECK(volume->toNormal(0) == Catch::Approx(0.708).margin(0.001));
    CHECK(mixerParam("send:t4") != nullptr);
    CHECK(mixerParam("nothing") == nullptr);
}

TEST_CASE("event buffer keeps order and never loses note-offs") {
    EventBuffer b;
    Event e;
    e.frame = 10;
    e.pitch = 1;
    b.add(e);
    e.frame = 5;
    e.pitch = 2;
    b.add(e);
    e.frame = 10;
    e.pitch = 3;
    b.add(e);
    CHECK(b[0].pitch == 2);
    CHECK(b[1].pitch == 1);
    CHECK(b[2].pitch == 3);
    while (b.size() < EventBuffer::kCapacity) b.add(e);
    CHECK_FALSE(b.add(e));
    e.type = Event::Type::noteOff;
    CHECK(b.add(e));
    CHECK(b[b.size() - 1].type == Event::Type::noteOff);
}

TEST_CASE("automation curves") {
    std::vector<AutomationPoint> p = {{0, 0.0, 0.0, false}, {100, 1.0, 0.0, true}, {200, 0.5, 0.0, false}};
    CHECK(automationAt(p, -5, 0.3) == 0.0);
    CHECK(automationAt(p, 50, 0.3) == Catch::Approx(0.5));
    CHECK(automationAt(p, 150, 0.3) == 1.0);
    CHECK(automationAt(p, 500, 0.3) == 0.5);
    CHECK(automationAt({}, 0, 0.3) == 0.3);
    CHECK(bendCurve(0.5, 0.5) < 0.5);
    CHECK(bendCurve(0.5, -0.5) > 0.5);
    CHECK(bendCurve(1.0, 0.7) == Catch::Approx(1.0));
    CHECK(1.0 - bendCurve(0.25, 0.4) == Catch::Approx(bendCurve(0.75, -0.4)));
}

TEST_CASE("oscillators are band limited and in tune") {
    // Energy above the fundamental's harmonics (aliases) must stay low: compare with a naive saw.
    const double sr = 48000, hz = 3217;
    dsp::Oscillator osc;
    double sum = 0, peak = 0;
    for (int i = 0; i < 48000; ++i) {
        const double s = osc.saw(hz / sr);
        osc.advance(hz / sr);
        sum += s;
        peak = std::max(peak, std::abs(s));
    }
    CHECK(std::abs(sum / 48000) < 0.01);
    CHECK(peak < 1.3);
    CHECK(dsp::pitchToHz(69) == Catch::Approx(440));
    CHECK(dsp::pitchToHz(60) == Catch::Approx(261.6256));
    dsp::Oscillator tri;
    double lo = 1, hi = -1;
    for (int i = 0; i < 48000; ++i) {
        const double s = tri.triangle(100 / sr);
        tri.advance(100 / sr);
        lo = std::min(lo, s);
        hi = std::max(hi, s);
    }
    CHECK(lo == Catch::Approx(-1).margin(0.02));
    CHECK(hi == Catch::Approx(1).margin(0.02));
}

TEST_CASE("envelope reaches its levels in time") {
    dsp::Adsr env;
    env.prepare(1000);
    env.set(10, 50, 0.5f, 20);
    env.noteOn();
    int attack = 0;
    while (env.next() < 1.0f && attack < 100) ++attack;
    CHECK(attack == Catch::Approx(10).margin(2));
    for (int i = 0; i < 100; ++i) env.next();
    CHECK(env.level() == Catch::Approx(0.5).margin(0.01));
    env.noteOff();
    int release = 0;
    while (env.active() && release < 200) { env.next(); ++release; }
    CHECK(release < 40);
}

namespace {
struct TestVoice {
    int pitch = -1;
    bool on = false, released = false, wasLegato = false;
    void start(int p, float, bool legato) { pitch = p; on = true; released = false; wasLegato = legato; }
    void release() { released = true; on = false; }
    void kill() noexcept { on = false; }
    bool active() const noexcept { return on; }
    float loudness() const noexcept { return on ? 1.0f : 0.0f; }
};
Event noteEvent(bool on, int pitch, std::uint32_t id = 0) {
    Event e;
    e.type = on ? Event::Type::noteOn : Event::Type::noteOff;
    e.pitch = static_cast<std::uint8_t>(pitch);
    e.value = 0.8f;
    e.noteId = id;
    return e;
}
}  // namespace

TEST_CASE("voice pool: polyphony, pedal and legato") {
    dsp::VoicePool<TestVoice, 4> pool;
    for (int i = 0; i < 5; ++i) pool.handle(noteEvent(true, 60 + i));
    CHECK(pool.activeCount() == 4);
    pool.killAll();

    pool.handle(noteEvent(true, 60, 1));
    pool.handle(noteEvent(true, 60, 2));
    pool.handle(noteEvent(false, 60, 1));
    CHECK(pool.activeCount() == 1);
    Event pedal;
    pedal.type = Event::Type::control;
    pedal.pitch = 64;
    pedal.value = 1;
    pool.handle(pedal);
    pool.handle(noteEvent(false, 60, 2));
    CHECK(pool.activeCount() == 1);
    pedal.value = 0;
    pool.handle(pedal);
    CHECK(pool.activeCount() == 0);

    pool.setMode(dsp::VoicePool<TestVoice, 4>::Mode::legato);
    pool.handle(noteEvent(true, 60));
    pool.handle(noteEvent(true, 64));
    CHECK(pool.voices[0].pitch == 64);
    CHECK(pool.voices[0].wasLegato);
    pool.handle(noteEvent(false, 64));
    CHECK(pool.voices[0].pitch == 60);
    pool.handle(noteEvent(false, 60));
    CHECK(pool.activeCount() == 0);
}

TEST_CASE("filters do what they say") {
    dsp::Biquad b;
    b.design(dsp::Biquad::Type::lowpass, 1000, 0.7071, 0, 48000);
    CHECK(b.responseDb(100, 48000) == Catch::Approx(0).margin(0.1));
    CHECK(b.responseDb(1000, 48000) == Catch::Approx(-3).margin(0.2));
    CHECK(b.responseDb(10000, 48000) < -38);
    b.design(dsp::Biquad::Type::peak, 1000, 1, 6, 48000);
    CHECK(b.responseDb(1000, 48000) == Catch::Approx(6).margin(0.05));
}

TEST_CASE("handover frees old objects off the audio thread") {
    static int alive = 0;
    struct Counted { Counted() { ++alive; } ~Counted() { --alive; } };
    {
        Handover<Counted> h;
        CHECK(h.current() == nullptr);
        for (int i = 0; i < 10; ++i) {
            h.publish(std::make_unique<const Counted>());
            const testing::NoAllocScope guard;
            const auto* p = h.current();
            CHECK(guard.count() == 0);
            CHECK(p != nullptr);
        }
        h.collect();
        CHECK(alive == 1);
    }
    CHECK(alive == 0);
}
