#include "Rig.h"

#define BITLODY_NOALLOC_IMPLEMENTATION
#include "support/NoAlloc.h"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;
using Catch::Approx;

namespace {

using Log = std::vector<std::string>;

// The colour that a view shows at a point.
Color pixel(Rig& r, const View& v, float x, float y) {
    const auto image = r.picture();
    const auto p = r.root.getLocalPoint(&v, juce::Point<float>(x, y));
    return Color::unpack(image.at(static_cast<int>(p.x), static_cast<int>(p.y)));
}

bool similar(Color a, Color b, int tolerance = 14) { return std::abs(a.r - b.r) <= tolerance && std::abs(a.g - b.g) <= tolerance && std::abs(a.b - b.b) <= tolerance; }

float gain(float db) { return std::pow(10.0f, db / 20.0f); }

void play(ScopeBuffer& buffer, double hz, float level = 0.5f, int samples = 8192) {
    static double phase = 0.0;
    std::vector<float> wave(static_cast<std::size_t>(samples));
    for (float& v : wave) {
        v = level * static_cast<float>(std::sin(phase));
        phase = std::fmod(phase + 2.0 * std::numbers::pi * hz / 48000.0, 2.0 * std::numbers::pi);
    }
    buffer.write(wave.data(), samples);
}

WaveformPeaksPtr loud(int channels = 1) {
    auto p = std::make_shared<WaveformPeaks>();
    p->channels = channels;
    p->frames = 64 * 1000;
    p->levels.push_back(std::vector<WaveformPeaks::Peak>(static_cast<std::size_t>(1000 * channels), WaveformPeaks::Peak{-100, 100}));
    return p;
}

}  // namespace

// ----------------------------------------------------------------------------------------- meters
TEST_CASE("the scale of a meter") {
    CHECK(LedMeter::place(0.0f) == 0.0f);
    CHECK(LedMeter::place(gain(-90.0f)) == 0.0f);
    CHECK(LedMeter::place(gain(20.0f)) == 1.0f);
    float last = 0.0f;
    for (int db = -70; db <= 6; ++db) {
        const float at = LedMeter::place(gain(static_cast<float>(db)));
        CHECK(at > last);
        last = at;
    }
    Rig r;
    auto& m = r.add<LedMeter>(100, 100, 12, 200);
    CHECK(m.yOf(6.0f) == Approx(0.0f));
    CHECK(m.yOf(-100.0f) == Approx(200.0f));
    m.showsClip = true;                          // the light needs room
    CHECK(m.yOf(6.0f) == Approx(6.0f));
}

TEST_CASE("a meter rises at once and falls smoothly") {
    Rig r;
    auto& m = r.add<LedMeter>(100, 100, 12, 200, 1);
    const Theme& t = *r.ui.theme;
    r.settle();
    const auto lit = [&](float db) { return !similar(pixel(r, m, 6, m.yOf(db)), t.meterOff, 6); };
    CHECK_FALSE(lit(-20.0f));
    m.setLevels(gain(-3.0f), 0.0f);
    r.frame();
    CHECK(lit(-20.0f));
    CHECK(lit(-7.0f));
    CHECK_FALSE(lit(1.0f));
    m.setLevels(0.0f, 0.0f);
    r.run(0.25);
    CHECK_FALSE(lit(-8.0f));                     // falling
    CHECK(lit(-40.0f));
    // The peak stays for a moment.
    const auto image = r.picture();
    int first = 0;
    while (first < 200 && similar(Color::unpack(image.at(106, 100 + first)), t.meterOff, 6)) ++first;
    CHECK(static_cast<float>(first) == Approx(m.yOf(-3.0f)).margin(5.0f));
    CHECK(r.settle() < 60 * 4);
    CHECK_FALSE(lit(-60.0f));
    CHECK(r.isIdle());
    m.setLevels(std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity());
    r.settle();
}

TEST_CASE("the clip light stays until somebody has seen it") {
    Rig r;
    auto& m = r.add<LedMeter>(100, 100, 12, 200);
    m.setLevels(1.5f, 0.5f);
    r.frame();
    CHECK_FALSE(m.isClipped());                  // it does not show it
    m.showsClip = true;
    m.setLevels(1.0f, 1.0f);
    r.frame();
    CHECK_FALSE(m.isClipped());                  // exactly 0 dB is fine
    m.setLevels(1.5f, 0.5f);
    r.frame();
    CHECK(m.isClipped());
    CHECK_FALSE(m.hintText().empty());
    m.setLevels(0.0f, 0.0f);
    r.settle();
    CHECK(m.isClipped());
    CHECK(similar(pixel(r, m, 6, 2), r.ui.theme->meterHigh));
    r.click(m, 6, 100);
    CHECK_FALSE(m.isClipped());
}

TEST_CASE("a meter asks its source once per frame, and not at all when nothing moves") {
    Rig r;
    auto& m = r.add<LedMeter>(100, 100, 12, 200);
    int asked = 0;
    float level = 0.5f;
    m.source = [&] {
        ++asked;
        return LedMeter::Levels{level, level};
    };
    r.ui.requestFrame();
    r.run(0.5);
    CHECK(asked == 30);
    level = 0.0f;
    r.settle();
    const int before = asked;
    CHECK(r.isIdle());
    CHECK(asked == before);
}

TEST_CASE("gain reduction hangs from the top") {
    Rig r;
    auto& m = r.add<LedMeter>(100, 100, 8, 200, 1, true, LedMeter::Kind::reduction);
    m.setLevels(gain(-12.0f), 1.0f);             // half of 24 dB
    r.frame();
    CHECK(similar(pixel(r, m, 4, 20), r.ui.theme->warn));
    CHECK(similar(pixel(r, m, 4, 90), r.ui.theme->warn));
    CHECK_FALSE(similar(pixel(r, m, 4, 120), r.ui.theme->warn));
    m.setLevels(1.0f, 1.0f);
    r.settle();
    CHECK(r.isIdle());
}

// ------------------------------------------------------------------------------------------ curve
TEST_CASE("the handles of a curve") {
    Rig r;
    auto& c = r.add<CurveDisplay>(100, 100, 212, 110);         // 200 x 100, 6 and 5 units from the edges
    Log log;
    float x = -1.0f, y = -1.0f, turned = 0.0f;
    c.onNodeBegin = [&](int n) { log.push_back("begin " + std::to_string(n)); };
    c.onNodeEnd = [&](int n) { log.push_back("end " + std::to_string(n)); };
    c.onNodeReset = [&](int n) { log.push_back("reset " + std::to_string(n)); };
    c.onNodeDrag = [&](int, float nx, float ny) { x = nx; y = ny; };
    c.onNodeWheel = [&](int, float n) { turned += n; };
    c.onBackground = [&](float nx, float ny) {
        log.push_back("background");
        x = nx;
        y = ny;
    };
    c.setNodes({{0.25f, 0.5f, "1"}, {0.75f, 0.5f, "2"}});
    r.press(c, 58, 54);                          // near enough
    CHECK(c.activeNode() == 0);
    r.drag(c, 68, 44);
    CHECK(x == Approx(0.3f));
    CHECK(y == Approx(0.6f));
    r.drag(c, 88, 44, kShift);
    CHECK(x == Approx(0.315f));
    r.drag(c, 900, 900);
    CHECK(x == 1.0f);
    CHECK(y == 0.0f);
    r.release(c, 900, 900);
    CHECK(log == Log{"begin 0", "end 0"});

    r.hover(c, 156, 55);
    CHECK(c.activeNode() == 1);
    r.wheel(c, 156, 55, 1.0f);
    CHECK(turned == Approx(1.0f));
    r.wheel(c, 156, 55, 1.0f, kShift);
    CHECK(turned == Approx(1.2f));
    r.wheel(c, 106, 20, 1.0f);                   // beside: for the page
    CHECK(r.root.wheels == 1);

    log.clear();
    r.click(c, 156, 55, {}, 2);
    CHECK(log.back() == "reset 1");
    r.click(c, 106, 30, {}, 2);
    CHECK(log.back() == "background");
    CHECK(x == Approx(0.5f));
    CHECK(y == Approx(0.75f));

    r.press(c, 156, 55);
    c.setNodes({});                              // the band was removed meanwhile
    CHECK(c.activeNode() == -1);
    r.drag(c, 160, 60);
    r.release(c, 160, 60);
}

TEST_CASE("a curve goes where it is told") {
    Rig r;
    auto& c = r.add<CurveDisplay>(100, 100, 212, 110, &Theme::accent);
    c.setPoints({{0.0f, 0.0f}, {0.5f, 0.8f}, {1.0f, 0.0f}});
    r.settle();
    const Color line = r.ui.theme->accent.lighter(0.15f);
    CHECK(similar(pixel(r, c, 106, 25), line, 25));
    CHECK_FALSE(similar(pixel(r, c, 106, 45), line, 25));
    c.setCurve([](float) { return 0.2f; });
    CHECK(r.settle() > 5);                       // grows into the new shape
    CHECK(similar(pixel(r, c, 60, 85), line, 25));
    c.setCurve([](float) { return 0.2f; });
    CHECK_FALSE(r.ui.frameRequested);            // the same again
    c.setCurve([](float x) { return x < 0.5f ? std::numeric_limits<float>::quiet_NaN() : 1.0e9f; });
    r.settle();
    r.picture();
    c.setMarker(0.5f);
    CHECK(r.ui.frameRequested);
    c.setPoints({});
    c.setPoints({{0.5f, 0.5f}});
    c.setPoints({{0.5f, 0.2f}, {0.5f, 0.7f}});   // a step
    r.settle();
    CHECK(r.isIdle());

    r.ui.reducedMotion = true;
    c.setCurve([](float x) { return x; });
    CHECK(r.settle() <= 2);
}

// --------------------------------------------------------------------------------------- waveform
TEST_CASE("a waveform can be scrubbed") {
    Rig r;
    auto& w = r.add<WaveformDisplay>(100, 100, 214, 60);       // 200 wide, 7 from the edge
    w.setPeaks(loud());
    r.click(w, 50, 30);                          // nobody listens
    std::vector<float> at;
    w.onSeek = [&](float p) { at.push_back(p); };
    r.press(w, 107, 30);
    r.drag(w, 157, 30);
    r.drag(w, 500, 30);
    r.drag(w, -100, 30);
    r.release(w, -100, 30);
    REQUIRE(at.size() == 4);
    CHECK(at[0] == Approx(0.5f));
    CHECK(at[1] == Approx(0.75f));
    CHECK(at[2] == 1.0f);
    CHECK(at[3] == 0.0f);
}

TEST_CASE("what has been played is coloured") {
    Rig r;
    auto& w = r.add<WaveformDisplay>(100, 100, 214, 60, WaveformDisplay::Style::solid, &Theme::solo);
    w.setPeaks(loud());
    w.setProgress(0.5f);
    r.settle();
    const Color played = pixel(r, w, 50, 20), rest = pixel(r, w, 160, 20);
    CHECK(similar(played, r.ui.theme->solo, 30));
    CHECK_FALSE(similar(rest, r.ui.theme->solo, 30));
    CHECK_FALSE(similar(rest, pixel(r, w, 160, 3), 10));       // and it is a waveform, not nothing
    w.setRange(0.0, 64.0 * 10);                  // closer
    CHECK(r.ui.frameRequested);
    r.settle();
    r.picture();
}

TEST_CASE("waiting for a waveform") {
    Rig r;
    auto& w = r.add<WaveformDisplay>(100, 100, 214, 60);
    CHECK(r.settle() < 5);
    w.setLoading(true);
    r.run(1.0);
    CHECK(r.ui.frameRequested);                  // a wave runs through
    w.setPeaks(loud(2));
    r.settle();
    CHECK(r.isIdle());
    w.setPeaks({});
    r.settle();
    auto broken = std::make_shared<WaveformPeaks>();           // a file without sound
    w.setPeaks(broken);
    r.settle();
    r.picture();
    w.setSize(3, 3);
    r.picture();
    w.setSize(0, 0);
    r.picture();
}

// ------------------------------------------------------------------------------- scope and spectrum
TEST_CASE("the oscilloscope comes to rest when the sound ends") {
    Rig r;
    ScopeBuffer sound;
    auto& s = r.add<ScopeDisplay>(100, 100, 200, 60, &sound);
    r.settle();
    CHECK(r.isIdle());
    const auto straight = r.picture();
    for (int i = 0; i < 20; ++i) {
        play(sound, 220.0, 0.8f, 800);
        r.ui.requestFrame();
        r.frame();
    }
    CHECK(r.ui.frameRequested);
    CHECK(r.picture().pixels != straight.pixels);
    CHECK(r.settle() < 60);
    CHECK(r.picture().pixels == straight.pixels);

    std::vector<float> bad(4096, std::numeric_limits<float>::quiet_NaN());
    sound.write(bad.data(), 4096);
    r.ui.requestFrame();
    r.settle();
    r.picture();
    s.setSource(nullptr);
    s.setLength(1 << 20);
    r.settle();
    CHECK(r.isIdle());
}

TEST_CASE("the wave stands still") {
    Rig r;
    ScopeBuffer sound;
    r.add<ScopeDisplay>(100, 100, 200, 60, &sound);
    play(sound, 187.5, 0.8f, 8192);              // 256 samples long
    r.frame();
    const auto first = r.picture();
    for (int i = 0; i < 5; ++i) {
        play(sound, 187.5, 0.8f, 701);           // any other phase
        r.ui.requestFrame();
        r.frame();
        const auto next = r.picture();
        int different = 0;
        for (std::size_t k = 0; k < first.pixels.size(); ++k) different += first.pixels[k] != next.pixels[k] ? 1 : 0;
        CHECK(different < 1200);                 // only what the sampling makes of it
    }
}

TEST_CASE("the spectrum shows a tone at its place") {
    CHECK(SpectrumDisplay::placeOf(20.0) == Approx(0.0f));
    CHECK(SpectrumDisplay::placeOf(20000.0) == Approx(1.0f));
    CHECK(SpectrumDisplay::hzAt(SpectrumDisplay::placeOf(440.0)) == Approx(440.0).epsilon(0.001));
    CHECK(std::isfinite(SpectrumDisplay::placeOf(0.0)));

    for (const auto style : {SpectrumDisplay::Style::curve, SpectrumDisplay::Style::bars}) {
        Rig r;
        ScopeBuffer sound;
        auto& s = r.add<SpectrumDisplay>(100, 100, 612, 110, &sound, style, &Theme::accent);
        s.setSampleRate(48000.0);
        r.settle();
        CHECK(r.isIdle());
        for (const double hz : {60.0, 1000.0, 9000.0}) {
            for (int i = 0; i < 12; ++i) {
                play(sound, hz, 0.5f, 4096);
                r.ui.requestFrame();
                r.frame();
            }
            const auto image = r.picture();
            // The highest thing in the picture.
            int best = -1;
            for (int y = 106; y < 200 && best < 0; ++y)
                for (int x = 106; x < 706 && best < 0; ++x)
                    if (const Color c = Color::unpack(image.at(x, y)); c.r > 190 && c.b < 190) best = x;
            INFO(hz << " Hz");
            CHECK(static_cast<float>(best - 106) / 600.0f == Approx(SpectrumDisplay::placeOf(hz)).margin(0.02f));
            r.settle();
        }
        CHECK(r.isIdle());
        s.setSource(nullptr);
        s.setSize(1, 1);
        r.settle();
        r.picture();
    }
}

// ------------------------------------------------------------------------------------- piano keys
TEST_CASE("the keys of a keyboard") {
    Rig r;
    auto& k = r.add<PianoKeys>(100, 100, 160, 100, false);
    k.setRange(60, 72);                          // eight white keys, 20 wide
    CHECK(k.pitchAt(10, 90) == 60);
    CHECK(k.pitchAt(20, 10) == 61);
    CHECK(k.pitchAt(21, 90) == 62);
    CHECK(k.pitchAt(159, 90) == 72);
    CHECK(k.pitchAt(161, 90) == -1);
    k.setRange(61, 70);                          // whole keys at both ends
    CHECK(k.pitchAt(1, 90) == 60);
    CHECK(k.pitchAt(159, 90) == 71);
    for (int p = 60; p <= 71; ++p) CHECK(k.pitchAt(k.keyArea(p).cx(), k.keyArea(p).bottom() - 1.0f) == p);
}

TEST_CASE("the keys beside a piano roll") {
    Rig r;
    auto& k = r.add<PianoKeys>(100, 100, 60, 240, true);
    k.setView(72.0, 10.0f);
    CHECK(k.pitchAt(5, 5) == 71);
    CHECK(k.pitchAt(5, 115) == 60);
    CHECK(k.keyArea(60).y == Approx(110.0f));
    CHECK(k.keyArea(60).h == Approx(10.0f));
    k.setView(128.5, 10.0f);                     // over the top
    CHECK(k.pitchAt(5, 1) == -1);
    k.setView(3.0, 10.0f);
    CHECK(k.pitchAt(5, 35) == -1);
    r.picture();
    k.setView(66.25, 10.0f);
    for (int p = 45; p < 66; ++p) CHECK(k.pitchAt(5, k.keyArea(p).cy()) == p);
}

TEST_CASE("playing with the mouse") {
    Rig r;
    auto& k = r.add<PianoKeys>(100, 100, 160, 100, false);
    k.setRange(60, 72);
    Log log;
    int velocity = 0;
    k.onNoteOn = [&](int p, int v) {
        log.push_back("on " + std::to_string(p));
        velocity = v;
    };
    k.onNoteOff = [&](int p) { log.push_back("off " + std::to_string(p)); };
    r.press(k, 10, 98);
    CHECK(log == Log{"on 60"});
    CHECK(velocity > 115);
    CHECK(k.isDown(60));
    r.drag(k, 12, 96);                           // still the same key
    r.drag(k, 30, 80);
    CHECK(log == Log{"on 60", "off 60", "on 62"});
    CHECK(velocity < 115);
    r.drag(k, 500, 500);                         // stays on the keyboard
    r.release(k, 500, 500);
    CHECK(log == Log{"on 60", "off 60", "on 62", "off 62", "on 72", "off 72"});
    CHECK_FALSE(k.isDown(72));

    log.clear();
    r.press(k, 10, 98);
    k.setVisible(false);
    CHECK(log == Log{"on 60", "off 60"});
    r.release(k, 10, 98);
    k.setVisible(true);
    r.press(k, 10, 98);
    k.setEnabled(false);
    CHECK(log == Log{"on 60", "off 60", "on 60", "off 60"});
    r.release(k, 10, 98);
    r.click(k, 10, 98);
    CHECK(log.size() == 4);
}

TEST_CASE("sounding keys light up and fade") {
    Rig r;
    auto& k = r.add<PianoKeys>(100, 100, 160, 100, false);
    k.setRange(60, 72);
    r.settle();
    std::bitset<128> notes;
    notes.set(60);
    k.setSounding(notes);
    r.frame();
    CHECK(k.isDown(60));
    CHECK(similar(pixel(r, k, 10, 70), r.ui.theme->keyDown, 30));
    CHECK(r.settle() < 5);                       // steady while it sounds
    CHECK(r.isIdle());
    k.setSounding({});
    CHECK(r.settle() > 5);
    CHECK(similar(pixel(r, k, 10, 70), r.ui.theme->keyWhite, 30));
    k.setSounding({});
    CHECK_FALSE(r.ui.frameRequested);
    CHECK_FALSE(k.isDown(-1));
    CHECK_FALSE(k.isDown(500));
}

// -------------------------------------------------------------------------------------- indicators
TEST_CASE("a progress bar moves only as long as there is something to do") {
    Rig r;
    auto& p = r.add<ProgressBar>(100, 100, 200, 20);
    CHECK(r.settle() < 5);
    p.setValue(0.42f);
    CHECK(p.hintText() == "42%");
    r.run(2.0);
    CHECK(r.ui.frameRequested);
    p.setValue(1.0f);
    r.settle();
    CHECK(r.isIdle());
    CHECK(similar(pixel(r, p, 195, 10), r.ui.theme->accent));
    p.setValue(0.0f);                            // the next task begins empty instead of running back
    r.frame();
    CHECK_FALSE(similar(pixel(r, p, 100, 10), r.ui.theme->accent));
    p.setValue(std::nullopt);
    r.run(1.0);
    CHECK(r.ui.frameRequested);
    CHECK_FALSE(p.value().has_value());
    r.ui.reducedMotion = true;
    r.settle();
    p.setValue(7.0f);
    CHECK(p.value() == 1.0f);
}

TEST_CASE("a spinner stops") {
    Rig r;
    auto& s = r.add<Spinner>(100, 100, 20, 20);
    r.run(1.0);
    CHECK(r.ui.frameRequested);
    s.setSpinning(false);
    r.settle();
    CHECK(r.isIdle());
}

TEST_CASE("badges") {
    Rig r;
    auto& b = r.add<Badge>(100, 100, 40, 16);
    r.settle();
    CHECK(b.idealWidth() == 16);
    b.setText({"128"});
    CHECK(b.idealWidth() > 20);
    r.settle();
    CHECK(similar(pixel(r, b, 5, 8), r.ui.theme->accent, 20));
    b.setText({"129"});
    r.settle();
    b.setText({});
    r.settle();
    CHECK_FALSE(similar(pixel(r, b, 5, 8), r.ui.theme->accent, 20));
    CHECK(r.isIdle());
}

TEST_CASE("chips") {
    Rig r;
    auto& c = r.add<Chip>(100, 100, 90, 22, Caption{"Bass", "贝斯"});
    Log log;
    c.toggles = true;
    c.onToggle = [&](bool on) { log.push_back(on ? "on" : "off"); };
    c.onClick = [&] { log.push_back("click"); };
    r.click(c, 40, 11);
    CHECK(c.isOn());
    CHECK(log == Log{"on", "click"});
    const int plain = c.idealWidth();
    c.onRemove = [&] { log.push_back("remove"); };
    CHECK(c.idealWidth() > plain);
    r.click(c, 80, 11);
    CHECK(log.back() == "remove");
    CHECK(c.isOn());
    r.press(c, 80, 11);                          // changed one's mind
    r.release(c, 40, 11);
    CHECK(log.size() == 3);
    c.enterFocus();
    CHECK(r.key(juce::KeyPress::spaceKey));
    CHECK_FALSE(c.isOn());
    CHECK(r.key(juce::KeyPress::deleteKey));
    CHECK(log.back() == "remove");
    c.setEnabled(false);
    r.click(c, 40, 11);
    CHECK(log.size() == 6);
}

TEST_CASE("a help box is as large as its text") {
    Rig r;
    TooltipContent brief(r.ui, {"Loop", "循环"}, "L", {});
    CHECK(brief.getWidth() < 120);
    TooltipContent detailed(r.ui, {"Humanise", "人性化"}, "Ctrl+Shift+H", {"Moves the selected notes a little in time and strength, so that they sound played.", "把选中的音符在时间和力度上稍微打散，听起来更像人弹的。"}, "hand-tap");
    CHECK(detailed.getWidth() <= 281);
    CHECK(detailed.getHeight() > brief.getHeight() + 20);
    const int before = detailed.getHeight();
    detailed.fit(160);
    CHECK(detailed.getHeight() > before);
    renderView(r.ui, detailed, 1.0f);
    TooltipContent plus(r.ui, {"Zoom in", "放大"}, "Ctrl++", {});
    renderView(r.ui, plus, 1.0f);
}

TEST_CASE("an empty panel offers the first step") {
    Rig r;
    auto& e = r.add<EmptyState>(100, 100, 360, 260, "music-notes", Caption{"No clip selected", "没有选中片段"}, Caption{"Double click in the arrangement to make one, or ask the AI for an idea.", "在编排区双击新建一个，或让 AI 给点灵感。"});
    int made = 0;
    auto& b = e.setAction({"New clip", "新建片段"}, "plus", [&] { ++made; });
    CHECK(e.getLocalBounds().contains(b.getBounds()));
    r.click(b);
    CHECK(made == 1);
    const int width = b.getWidth();
    r.ui.chinese = true;
    r.ui.requestFrame();
    r.settle();
    CHECK(b.getWidth() != width);                // fits the other language
    e.setSize(80, 40);
    r.picture();
}

TEST_CASE("only the branded empty panel shows the full-colour note") {
    Rig r;
    r.add<EmptyState>(100, 100, 200, 150, "bitlody-note", Caption{"Quiet"});
    r.add<EmptyState>(320, 100, 200, 150, "music-notes", Caption{"Quiet"});
    const auto image = r.picture();
    const auto hasMeterColours = [&](int centre) {
        bool warm = false, green = false;
        for (int y = 130; y < 190; ++y) {
            for (int x = centre - 28; x < centre + 28; ++x) {
                const Color c = Color::unpack(image.at(x, y));
                warm |= c.r > 185 && c.r > c.g + 30;
                green |= c.g > 185 && c.g > c.r + 30;
            }
        }
        return warm && green;
    };
    CHECK(hasMeterColours(200));
    CHECK_FALSE(hasMeterColours(420));
}

TEST_CASE("a splitter follows the pointer although it moves itself") {
    Rig r;
    auto& s = r.add<Splitter>(300, 100, 8, 400, true);
    int left = 300, before = 0, ends = 0, resets = 0;
    s.onBegin = [&] { before = left; };
    s.onDrag = [&](float d) {
        left = std::clamp(before + static_cast<int>(std::lround(d)), 200, 500);
        s.setTopLeftPosition(left, 100);
    };
    s.onEnd = [&] { ++ends; };
    s.onReset = [&] { ++resets; };
    r.input.press(304, 200);
    for (int x = 310; x <= 404; x += 7) r.input.drag(static_cast<float>(x), 230);
    r.input.drag(404, 230);
    CHECK(left == 400);
    r.input.drag(900, 230);
    CHECK(left == 500);
    r.input.drag(354, 230);
    CHECK(left == 350);
    r.input.release(354, 230);
    CHECK(ends == 1);
    r.click(s, 4, 100, {}, 2);
    CHECK(resets == 1);
}

// ------------------------------------------------------------------------------------- no memory
TEST_CASE("pictures of sound allocate nothing per frame") {
    Rig r;
    ScopeBuffer sound;
    auto& meter = r.add<LedMeter>(10, 10, 12, 200);
    meter.showsClip = true;
    auto& curve = r.add<CurveDisplay>(50, 10, 200, 100);
    curve.setCurve([](float x) { return x; });
    curve.setNodes({{0.5f, 0.5f, "1"}});
    auto& wave = r.add<WaveformDisplay>(50, 120, 200, 60);
    wave.setPeaks(loud(2));
    r.add<ScopeDisplay>(260, 10, 200, 60, &sound);
    r.add<SpectrumDisplay>(260, 80, 200, 100, &sound).showsScale = true;
    r.add<SpectrumDisplay>(260, 190, 200, 100, &sound, SpectrumDisplay::Style::bars);
    auto& keys = r.add<PianoKeys>(10, 300, 400, 100, false);
    auto& roll = r.add<PianoKeys>(480, 10, 60, 300, true);
    auto& knob = r.add<Knob>(600, 10, 48, 50, ParamSpec::percent("mix", "Mix", "混合", 30.0));
    auto& progress = r.add<ProgressBar>(600, 100, 200, 20);
    r.add<Spinner>(600, 130, 20, 20);

    // One canvas for all frames: a new one makes room for its stacks of offsets and clips, which is not our concern.
    gfx::DrawList list;
    list.reset(900, 700, 1.0f, r.ui.theme->window);
    gfx::Canvas canvas(list, r.ui.gfx);
    std::vector<float> block(800);
    int allocated = 0;
    for (int i = 0; i < 90; ++i) {
        for (std::size_t k = 0; k < block.size(); ++k) block[k] = 0.5f * static_cast<float>(std::sin(static_cast<double>(i * 800 + static_cast<int>(k)) * 0.05 * (1.0 + i % 7)));
        sound.write(block.data(), static_cast<int>(block.size()));
        std::bitset<128> notes;
        notes.set(static_cast<std::size_t>(50 + i % 20));
        const NoAllocScope guard;
        meter.setLevels(0.1f * static_cast<float>(i % 11), 0.5f);
        curve.setMarker(static_cast<float>(i % 60) / 60.0f);
        wave.setProgress(static_cast<float>(i) / 90.0f);
        keys.setSounding(notes);
        roll.setSounding(notes);
        roll.setView(80.0 + 0.1 * (i % 30), 12.0f);       // letters are drawn once and then remembered
        knob.setLive(static_cast<double>(i));
        progress.setValue(static_cast<float>(i) / 100.0f);
        tickTree(r.root, 1.0 / 60.0);
        list.reset(900, 700, 1.0f, r.ui.theme->window);
        canvas.time = 100.0 + i / 60.0;
        drawTree(r.root, canvas);
        if (i >= 30) allocated += guard.count();          // after everything has found its size
    }
    CHECK(allocated == 0);
}
