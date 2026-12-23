// What the instruments cost, printed as voices per core at 48 kHz. The limits are those of the design and only
// hold for optimised builds.
#include "Rig.h"
#include "SoundFontFile.h"
#include "support/Patience.h"

#include <catch_amalgamated.hpp>

#include <cstdio>
#include <ctime>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

using Settings = std::vector<std::pair<std::string, double>>;

// Percent of one core while `notes` keys are held: the best of many short runs, which other programs disturb least.
// On Windows std::clock() measures real time, elsewhere the time of this program alone.
double cost(Rig& rig, int notes) {
    double best = 1.0e9;
    constexpr double seconds = 0.2;
    for (int run = 0; run < 15; ++run) {
        rig.restart();                              // plucked strings do not sound for ever
        for (int i = 0; i < notes; ++i) rig.on(0.0, 36 + 48 * i / notes);
        rig.render(0.05);
        const std::clock_t start = std::clock();
        rig.render(seconds, 256);
        best = std::min(best, 100.0 * static_cast<double>(std::clock() - start) / CLOCKS_PER_SEC / seconds);
    }
    return best;
}
void report(const char* what, int notes, double percent) { std::printf("%-44s %2d notes %5.2f %% of a core, %5.0f notes per core\n", what, notes, percent, 100.0 * notes / std::max(0.001, percent)); }

void limit(double percent, double most) {
#ifdef NDEBUG
    CHECK(percent < most * bitlody::testing::slowness());
#else
    CHECK(percent > 0.0);
    static_cast<void>(most);
#endif
}

}  // namespace

TEST_CASE("analog: sixteen ordinary notes cost less than four percent of a core") {
    const TempFont font(FontWriter::write({fontTone(100, 60, 69)}, {{"Tone", 0, 0, {{0}, {0}}}}));
    struct Case { const char *what, *type; double most; Settings settings; };
    const std::vector<Case> cases = {
        {"poly, first preset", "poly", 4, {}},
        {"poly, ladder with drive", "poly", 8, {{"filter_type", 4}, {"drive", 40}}},
        {"poly, both LFOs, noise, sub and ring", "poly", 4, {{"lfo1_amount", 5}, {"lfo2_amount", 20}, {"noise_level", 10}, {"sub_level", 50}, {"ring_mod", 20}}},
        {"sampler, built-in tone", "sampler", 4, {}},
        {"sampler with filter", "sampler", 4, {{"filter_type", 1}, {"filter_slope", 1}}},
        {"soundfont, two samples per note", "soundfont", 4, {}},
        {"pluck, first preset", "pluck", 4, {}},
        {"pluck, stiff rattling pairs", "pluck", 8, {{"strings", 1}, {"stiffness", 30}, {"buzz", 40}}},
    };
    for (const Case& c : cases) {
        INFO(c.what);
        Rig rig(c.type);
        if (std::string(c.type) == "soundfont") rig.state({{"file", font.path()}});
        for (const auto& [id, value] : c.settings) rig.set(id, value);
        if (std::string(c.type) == "poly") rig.set("sustain", 100);
        const double percent = cost(rig, 16);
        CHECK(rig.device->visuals.voices.load() == 16);
        report(c.what, 16, percent);
        limit(percent, c.most);
    }
}

TEST_CASE("analog: a supersaw chord in seven-voice unison costs less than twelve percent of a core") {
    for (const bool ladder : {false, true}) {
        Rig rig("poly");
        for (const auto& [id, value] : Settings{{"osc1_wave", 4}, {"osc2_wave", 4}, {"unison", 7}, {"sustain", 100}, {"filter_type", ladder ? 4 : 0}}) rig.set(id, value);
        const double percent = cost(rig, 4);
        report(ladder ? "poly, 98 saws per note, ladder" : "poly, 98 saws per note", 4, percent);
        limit(percent, 12.0);
    }
}

TEST_CASE("analog: silent instruments cost next to nothing") {
    for (const DeviceSpec& spec : analogDevices()) {
        INFO(spec.type);
        Rig rig(spec.type);
        limit(cost(rig, 0), 0.3);
    }
}
