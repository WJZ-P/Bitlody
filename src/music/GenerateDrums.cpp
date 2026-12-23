// Drum patterns by genre, and Euclidean rhythms.
#include "music/Generate.h"

#include "music/GenerateDetail.h"
#include "music/Rhythm.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <utility>

namespace bitlody::music {

using namespace detail;

namespace {

// Patterns are bars of 4/4, one character per step: X accent, x hit, g ghost, 1-9 levels in between, d t q two to
// four hits inside the step, - nothing. Two-bar patterns are twice as long. A part plays from one density up to
// another.
enum class Role { kick, back, time, colour };       // back: the backbeat; colour: everything that could be left out

struct Part {
    Role role;
    int pitch;
    const char* pattern;
    double from = 0.0, to = 2.0;
};

struct Groove {
    int stepsPerBeat = 4;                           // 3 for a shuffled feel written in triplets
    std::vector<Part> parts;
    const char* moreKicks = "";                     // steps where a variation may add a kick
    enum class Fill { toms, roll, stop, light } fill = Fill::toms;
    bool crash = true;                              // after a fill
    bool halfTime = false;                          // the backbeat comes on three
    bool oneVoice = false;                          // like the noise channel of a sound chip: one hit at a time
};

using namespace drum;

const std::vector<Groove>& grooves() {
    using F = Groove::Fill;
    using enum Role;
    static const std::vector<Groove> all = {
        /* house */ {4, {
            {kick, drum::kick, "X---x---x---x---"}, {back, clap, "----X-------X---"},
            {time, openHat, "--x---x---x---x-", 0.15}, {time, hat, "5--55--55--55--5", 0.4, 0.7}, {time, hat, "5g-55g-55g-55g-5", 0.7},
            {colour, conga, "---5--5-------5----5--5-----5-5-", 0.6}, {colour, shaker, "6g5g6g5g6g5g6g5g", 0.8}},
            "-------x--x----x", F::roll},
        /* techno */ {4, {
            {kick, drum::kick, "X---x---x---x---"}, {back, clap, "----6-------6---", 0.3},
            {time, openHat, "--x---x---x---x-", 0.1}, {time, hat, "55-555-555-555-5", 0.4},
            {colour, rim, "---5--5----5--5----5--5----5-5--", 0.55}, {colour, tom3, "-34--34--34--34-", 0.75}, {colour, ride, "x---5---x---5---", 0.85}},
            "---------------x", F::roll},
        /* trance */ {4, {
            {kick, drum::kick, "X---x---x---x---"}, {back, clap, "----X-------X---"},
            {time, openHat, "--X---X---X---X-", 0.1}, {time, hat, "5g-g5g-g5g-g5g-g", 0.35},
            {colour, shaker, "g5g6g5g6g5g6g5g6", 0.65}, {colour, ride, "x---x---x---x---", 0.85}},
            "---------------x", F::roll},
        /* disco */ {4, {
            {kick, drum::kick, "X---x---x---x---"}, {back, snare, "----X-------X---"},
            {time, openHat, "--x---x---x---x-", 0.1}, {time, hat, "x5-5x5-5x5-5x5-5", 0.25},
            {colour, clap, "----x-------x---", 0.45}, {colour, tambourine, "6g6g6g6g6g6g6g6g", 0.65}, {colour, cowbell, "x---x-x---x-x---", 0.85}},
            "-------x-------x", F::toms},
        /* dnb */ {4, {
            {kick, drum::kick, "X---------X-----X---------X--6--"}, {back, snare, "----X-------X---"},
            {time, hat, "x-5-x-5-x-5-x-5-", 0.1, 0.65}, {time, hat, "xg5gxg5gxg5gxg5g", 0.65}, {time, openHat, "--------------x-", 0.45},
            {colour, snare, "-------g-g-----g", 0.3}, {colour, ride, "x---5---x---5---", 0.8}},
            "--x----x--------", F::roll},
        /* breakbeat */ {4, {
            {kick, drum::kick, "X-x-------xx----X-x-------x-----"}, {back, snare, "----X-------X-------X---------X-"},
            {time, ride, "x-5-x-5-x-5-x-5-", 0.1, 0.8}, {time, hat, "x5x5x5x5x5x5x5x5", 0.8},
            {colour, snare, "-------4-4-----4-------4-4--4---", 0.25}, {colour, openHat, "--------------x-", 0.6}},
            "-------x-------x", F::roll},
        /* uk garage */ {4, {
            {kick, drum::kick, "X---------x-----X------x--x-----"}, {back, snare, "----X-------X---"},
            {time, openHat, "--x---x---x---x-", 0.15}, {time, hat, "5--55-----5g---5", 0.35},
            {colour, clap, "----x-------x---", 0.5}, {colour, rim, "-------5-5-----5---5---5-5------", 0.55}, {colour, shaker, "5g6g5g6g5g6g5g6g", 0.8}},
            "---x---x-------x", F::stop},
        /* jersey club */ {4, {
            {kick, drum::kick, "X---x---x--x--x-"}, {back, clap, "----x-------x---"},
            {time, hat, "--x---x---x---x-", 0.2, 0.6}, {time, hat, "x-x-x-x-x-x-x-dd", 0.6},
            {colour, snare, "------------------------------qq", 0.4}, {colour, openHat, "--5---5---5---5-", 0.7}, {colour, rim, "---5--5----5--5-", 0.8}},
            "------x---------", F::roll},
        /* trap */ {4, {
            {kick, drum::kick, "X------x--x-----X--x------x--x--"}, {back, snare, "--------X-------"}, {back, clap, "--------x-------", 0.3},
            {time, hat, "x-6-x-6-x-6-x-6-", 0.1, 0.4}, {time, hat, "x-6-x-6-x-6-x-t-x-6-x-6dx-6-x-qq", 0.4, 0.75}, {time, hat, "x-6-xtx-x-6-x-d-x-tdx-6-x6qqx-tt", 0.75},
            {colour, openHat, "------x-----------------------x-", 0.5}, {colour, rim, "-----------5----------5-----5---", 0.65}},
            "---x---------x-x", F::stop, true, true},
        /* hip hop */ {4, {
            {kick, drum::kick, "X------x--X-----X--x---x--X-----"}, {back, snare, "----X-------X---"},
            {time, hat, "x-5-x-5-x-5-x-5-", 0.1, 0.8}, {time, hat, "xg5gxg5gxg5gxg5g", 0.8},
            {colour, snare, "---------g-----g-------g-g------", 0.45}, {colour, openHat, "------------------------------x-", 0.55}, {colour, shaker, "--5---5---5---5-", 0.7}},
            "-----x-------x-x", F::stop, false},
        /* lo-fi */ {4, {
            {kick, drum::kick, "x------5--x-----x--5---5--x-----"}, {back, snare, "----7-------7---"},
            {time, hat, "6-4-6-4-6-4-6-4-", 0.1, 0.75}, {time, hat, "6-4g6-4g6g4-6-4g", 0.75},
            {colour, rim, "-------3--3-------3--------3----", 0.45}, {colour, openHat, "------------------------------4-", 0.55}, {colour, shaker, "--4---4---4---4-", 0.65}},
            "-------------x-x", F::light, false},
        /* reggaeton */ {4, {
            {kick, drum::kick, "X---x---x---x---"}, {back, snare, "---X--x----X--x-"},
            {time, hat, "x-5-x-5-x-5-x-5-", 0.2, 0.75}, {time, hat, "xg5gxg5gxg5gxg5g", 0.75},
            {colour, rim, "---6--6----6--6-", 0.4}, {colour, openHat, "--------------6-", 0.6}, {colour, conga, "--5---55--5---55", 0.7}},
            "", F::stop},
        /* pop */ {4, {
            {kick, drum::kick, "X-----x-X-----x-"}, {back, snare, "----X-------X---"},
            {time, hat, "x-5-x-5-x-5-x-5-", 0.1, 0.7}, {time, hat, "xg5gxg5gxg5gxg5g", 0.7},
            {colour, clap, "----x-------x---", 0.4}, {colour, tambourine, "--5---5---5---5-", 0.55}, {colour, openHat, "--------------x-", 0.65}, {colour, shaker, "6g5g6g5g6g5g6g5g", 0.85}},
            "---x------x--x--", F::toms},
        /* k-pop */ {4, {
            {kick, drum::kick, "X--x--x---x-----X--x--x---x--xx-"}, {back, snare, "----X-------X---"}, {back, clap, "----X-------X---", 0.2},
            {time, hat, "--x---x---x---x-", 0.1, 0.4}, {time, hat, "x-6-x-6xx-6-x-ddx-6-x-6xx-6-x6tt", 0.4},
            {colour, openHat, "------x---------------x-------x-", 0.45}, {colour, tom2, "---------------------------66-6-", 0.6}, {colour, shaker, "g5g6g5g6g5g6g5g6", 0.75}},
            "-------x-------x", F::roll},
        /* ballad */ {4, {
            {kick, drum::kick, "x-------x-6-----x-----6-x-------"}, {back, rim, "----x-------x---", 0.0, 0.45}, {back, snare, "----x-------x---", 0.45},
            {time, hat, "6-4-6-4-6-4-6-4-", 0.15, 0.8}, {time, ride, "x-5-x-5-x-5-x-5-", 0.8},
            {colour, snare, "---------------g-------g-g------", 0.6}, {colour, tambourine, "----5-------5---", 0.7}},
            "------x-------x-", F::toms},
        /* rock */ {4, {
            {kick, drum::kick, "X-------X-x-----"}, {back, snare, "----X-------X---"},
            {time, hat, "X-x-X-x-X-x-X-x-", 0.1, 0.85}, {time, ride, "X-x-X-x-X-x-X-x-", 0.85},
            {colour, openHat, "--------------x-", 0.5, 0.85}, {colour, snare, "-------g-g-----g", 0.65}, {colour, tambourine, "--5---5---5---5-", 0.8}},
            "--x----x------x-", F::toms},
        /* metal */ {4, {
            {kick, drum::kick, "X-xxX-xxX-xxX-xx", 0.0, 0.6}, {kick, drum::kick, "XxxxXxxxXxxxXxxx", 0.6}, {back, snare, "----X-------X---"},
            {time, ride, "X---X---X---X---", 0.1, 0.7}, {time, china, "X---X---X---X---", 0.7},
            {colour, hat, "--x---x---x---x-", 0.4}},
            "", F::toms},
        /* funk */ {4, {
            {kick, drum::kick, "X-x-------x--x--"}, {back, snare, "----X-------X---"},
            {time, hat, "X-x-X-x-X-x-X-x-", 0.1, 0.4}, {time, hat, "X5x5X5x5X5x5X5-5", 0.4},
            {colour, snare, "-------g-g-g---g", 0.25}, {colour, openHat, "--------------x-", 0.4}, {colour, cowbell, "x---x---x---x---", 0.8}},
            "---x---x-------x", F::toms},
        /* synthwave */ {4, {
            {kick, drum::kick, "X-------X-------", 0.0, 0.5}, {kick, drum::kick, "X---x---x---x---", 0.5}, {back, snare, "----X-------X---"},
            {time, hat, "x-6-x-6-x-6-x-6-", 0.1, 0.45}, {time, hat, "x565x565x565x565", 0.45},
            {colour, clap, "----x-------x---", 0.4}, {colour, tom2, "--------------------------x-----", 0.6}, {colour, tom3, "----------------------------x-x-", 0.6}, {colour, openHat, "--x---x---x---x-", 0.75}},
            "------x-------x-", F::toms},
        /* chiptune */ {4, {
            {kick, drum::kick, "X-----x-x-------"}, {back, snare, "----X-------X---"},
            {time, hat, "--x---x---x---x-", 0.1, 0.6}, {time, hat, "g5xg-5xg-5xg-5x5", 0.6},
            {colour, openHat, "--------------x-", 0.4}},
            "---x---x--x-----", F::roll, false, false, true},
        /* bossa */ {4, {
            {kick, drum::kick, "x-----6-x-----6-"}, {back, rim, "x-----x-----x-------x-----x-----"},
            {time, hat, "6-4-6-4-6-4-6-4-", 0.15}, {time, pedalHat, "----6-------6---", 0.35},
            {colour, shaker, "5g6g5g6g5g6g5g6g", 0.6}, {colour, conga, "------------5-5-", 0.75}},
            "", F::light, false},
        /* jazz */ {3, {
            {time, ride, "x--X-6x--X-6"}, {time, pedalHat, "---x-----x--", 0.1},
            {kick, drum::kick, "3--3--3--3--", 0.3},
            {colour, snare, "-----g--------g--g------", 0.45}, {colour, drum::kick, "-----------5------5-----", 0.65}, {colour, rim, "---------5--", 0.75}},
            "", F::light, false},
    };
    return all;
}

// Two beats that lead on to the next bar, eight steps (six in triplets); short bars play only the end of them. The
// kick goes on where a fill leaves it alone.
struct FillFigure {
    bool keepKick;
    std::vector<std::pair<int, const char*>> lanes;
};

const std::vector<FillFigure>& fillFigures(Groove::Fill kind, int stepsPerBeat) {
    static const std::vector<FillFigure> toms = {
        {true, {{snare, "x6x6----"}, {tom1, "----x6--"}, {tom3, "------xX"}}},
        {true, {{snare, "X--x----"}, {tom1, "---x--x-"}, {tom2, "-----x--"}, {tom3, "-------X"}}},
        {true, {{snare, "x---x---"}, {tom1, "-xx-----"}, {tom2, "-----xx-"}, {tom3, "---x---X"}}},
        {false, {{snare, "X-xxX-X-"}, {tom3, "-----x-X"}, {drum::kick, "X-----X-"}}}};
    static const std::vector<FillFigure> roll = {
        {true, {{snare, "4-5-6789"}}},
        {false, {{drum::kick, "x-------"}, {snare, "4-5-67dd"}}},
        {false, {{drum::kick, "X--x----"}, {clap, "----X-XX"}}},
        {true, {{snare, "---5-6x8"}, {tom2, "x--x----"}}}};
    static const std::vector<FillFigure> stop = {
        {false, {{drum::kick, "x-------"}, {hat, "x-x-tttt"}, {snare, "------X-"}}},
        {false, {{drum::kick, "x--x----"}, {snare, "----X-xX"}}},
        {false, {{drum::kick, "x-----x-"}, {clap, "----X---"}, {hat, "x-x-x-qq"}}}};
    static const std::vector<FillFigure> light = {
        {true, {{hat, "6-4-----"}, {rim, "---5--x-"}}},
        {true, {{hat, "6-4-6-4-"}, {snare, "----7-45"}}},
        {false, {{drum::kick, "x-------"}, {snare, "--4-7-56"}}}};
    static const std::vector<FillFigure> triplets = {
        {true, {{ride, "x-----"}, {snare, "--5x-6"}}},
        {true, {{ride, "x--x--"}, {snare, "-45-45"}}},
        {true, {{snare, "x-5---"}, {tom2, "---x-6"}}}};
    if (stepsPerBeat == 3) return triplets;
    switch (kind) {
        case Groove::Fill::toms: return toms;
        case Groove::Fill::roll: return roll;
        case Groove::Fill::stop: return stop;
        case Groove::Fill::light: break;
    }
    return light;
}

// Which beat of the 4/4 pattern each beat of a bar plays. Longer bars are fours with a three or a two behind them;
// a three is kick, backbeat, backbeat, or in half time kick, nothing, backbeat.
std::vector<int> beatOrder(int beats, bool halfTime) {
    std::vector<int> out;
    while (beats > 0) {
        const int group = beats == 5 ? 3 : std::min(beats, 4);
        const int first = out.empty() || halfTime ? 0 : 2;
        if (group == 4) out.insert(out.end(), {0, 1, 2, 3});
        if (group == 3) out.insert(out.end(), {first, 1, halfTime ? 2 : 3});
        if (group == 2) out.insert(out.end(), {first, halfTime ? 2 : first + 1});
        if (group == 1) out.push_back(first);
        beats -= group;
    }
    return out;
}

struct Strike {
    int step = 0;
    char level = 'x';
    int pitch = 0;
    Role role = Role::colour;
};

double levelOf(char c) noexcept {
    if (c == 'X') return 1.18;
    if (c == 'g') return 0.48;
    if (c >= '1' && c <= '9') return 0.14 * (c - '0');
    return 1.0;
}

class DrumWriter {
public:
    explicit DrumWriter(const DrumOptions& options)
        : options_(options), groove_(grooves()[static_cast<std::size_t>(options.genre)]), bar_(barTicks(options.meter)),
          byPulse_((options.meter.den >= 8 && options.meter.num % 3 == 0) || bar_ % (kTicksPerBeat / groove_.stepsPerBeat) != 0),
          stepsPerBeat_(byPulse_ ? 4 : groove_.stepsPerBeat), step_(kTicksPerBeat / stepsPerBeat_), steps_(static_cast<int>((bar_ + step_ - 1) / step_)),
          // In odd eighths the 4/4 pattern simply breaks off.
          beats_(options.meter.den < 8 ? beatOrder(static_cast<int>(bar_ / kTicksPerBeat), groove_.halfTime) : std::vector<int>{0, 1, 2, 3}), dice_(options.seed) {}

    std::vector<Note> write() {
        const int bars = std::clamp(options_.bars, 1, 256);
        const auto fillsAfter = [&](int bar) { return options_.fillEvery > 0 && bars > 1 && (bar == bars - 1 || (bar + 1) % options_.fillEvery == 0); };
        for (int bar = 0; bar < bars; ++bar) {
            auto strikes = byPulse_ ? pulseBar() : grooveBar(bar);
            if (bar > 0 && dice_.chance(options_.variation)) vary(strikes);
            if (fillsAfter(bar)) fill(strikes);
            if (groove_.crash && fillsAfter(bar == 0 ? bars - 1 : bar - 1)) {
                std::erase_if(strikes, [](const Strike& s) { return s.step == 0 && s.role == Role::time; });
                strikes.push_back({0, 'X', crash, Role::time});
            }
            for (const auto& s : strikes) emit(s, bar * bar_);
        }
        if (groove_.oneVoice) keepOneVoice();
        tidy(notes_, bars * bar_);
        return std::move(notes_);
    }

private:
    bool active(const Part& p) const noexcept { return options_.density >= p.from && options_.density < p.to; }

    std::vector<Strike> grooveBar(int bar) const {
        std::vector<Strike> out;
        for (const auto& part : groove_.parts) {
            if (!active(part)) continue;
            const int patternBar = 4 * stepsPerBeat_, patternBars = std::max(1, static_cast<int>(std::strlen(part.pattern)) / patternBar);
            for (int s = 0; s < steps_; ++s) {
                const int beat = beats_[static_cast<std::size_t>(s / stepsPerBeat_) % beats_.size()];
                const char c = part.pattern[(bar % patternBars) * patternBar + beat * stepsPerBeat_ + s % stepsPerBeat_];
                if (c != '-') out.push_back({s, c, part.pitch, part.role});
            }
        }
        return out;
    }

    // Bars that no 4/4 pattern fits (6/8, 9/8, 12/8, triplets in 7/8) have patterns of their own, played with the
    // sounds of the genre: the kick on the first pulse, the backbeat on the second, eighths in between.
    std::vector<Strike> pulseBar() const {
        std::vector<Strike> out;
        const auto pulses = barPulses(options_.meter);
        const auto stepAt = [&](Tick t) { return static_cast<int>(t / step_); };
        const int unit = std::max(1, stepAt(bar_ / std::max(1, options_.meter.num)));       // steps per eighth
        int timekeeper = -1;
        bool kicks = false;
        for (const auto& part : groove_.parts) {
            if (!active(part) || (part.role == Role::kick && kicks)) continue;
            kicks = kicks || part.role == Role::kick;
            for (std::size_t p = 0; p < pulses.size(); ++p) {
                const bool backbeat = pulses.size() % 2 == 1 ? p > 0 : p % 2 == 1;
                if (part.role == Role::kick && !backbeat) {
                    out.push_back({stepAt(pulses[p]), 'X', part.pitch, part.role});
                    if (options_.density >= 0.4 && p + 1 < pulses.size()) out.push_back({stepAt(pulses[p + 1]) - unit, '7', part.pitch, part.role});
                }
                if (part.role == Role::back && backbeat) out.push_back({stepAt(pulses[p]), 'X', part.pitch, part.role});
            }
            if (part.role == Role::time && timekeeper < 0) {
                timekeeper = part.pitch == openHat ? hat : part.pitch;
                for (int s = 0; s < steps_; s += unit)
                    out.push_back({s, std::find(pulses.begin(), pulses.end(), s * step_) != pulses.end() ? 'x' : '5', timekeeper, part.role});
            }
        }
        if (unit >= 2 && timekeeper >= 0 && options_.density >= 0.75)
            for (int s = 1; s < steps_; s += 2) out.push_back({s, 'g', timekeeper, Role::time});
        return out;
    }

    static bool taken(const std::vector<Strike>& strikes, int step, auto matches) {
        return std::any_of(strikes.begin(), strikes.end(), [&](const Strike& s) { return s.step == step && matches(s); });
    }

    // One or two small changes that leave the kick on one and the backbeat alone.
    void vary(std::vector<Strike>& strikes) {
        const int changes = 1 + dice_.below(2);
        for (int i = 0; i < changes; ++i) {
            const int kind = dice_.below(4);
            for (int k = 0; k < 4 && !change((kind + k) % 4, strikes); ++k) {}
        }
    }

    // Returns false when there is no place for this kind of change.
    bool change(int kind, std::vector<Strike>& strikes) {
        const auto isBack = [](const Strike& s) { return s.role == Role::back; };
        std::vector<int> spots;
        const auto anySpot = [&] { return spots[static_cast<std::size_t>(dice_.below(static_cast<int>(spots.size())))]; };
        switch (kind) {
            case 0:                                                 // one more kick
                for (int s = 0; s < std::min(steps_, static_cast<int>(std::strlen(groove_.moreKicks))) && !byPulse_; ++s)
                    if (groove_.moreKicks[s] != '-' && !taken(strikes, s, [&](const Strike& o) { return o.role == Role::kick || isBack(o); })) spots.push_back(s);
                if (spots.empty()) return false;
                strikes.push_back({anySpot(), '7', drum::kick, Role::kick});
                return true;
            case 1: {                                               // a ghost note just before or a beat after a backbeat, or anywhere off the beat when there is none
                const bool free = std::none_of(strikes.begin(), strikes.end(), isBack);
                for (int s = 1; s < steps_; ++s) {
                    const auto beside = [&](const Strike& b) { return isBack(b) && b.pitch == snare && (s == b.step - 1 || s == b.step + stepsPerBeat_ - 1); };
                    if (s % stepsPerBeat_ != 0 && (free || std::any_of(strikes.begin(), strikes.end(), beside)) && !taken(strikes, s, [&](const Strike& o) { return isBack(o) || o.pitch == snare; }))
                        spots.push_back(s);
                }
                if (spots.empty() || options_.density < 0.2) return false;
                strikes.push_back({anySpot(), 'g', snare, Role::colour});
                return true;
            }
            case 2: {                                               // one closed hat opens
                for (std::size_t k = 0; k < strikes.size(); ++k)
                    if (strikes[k].role == Role::time && strikes[k].pitch == hat && strikes[k].step % stepsPerBeat_ == 2) spots.push_back(static_cast<int>(k));
                if (spots.empty() || groove_.oneVoice) return false;
                auto& chosen = strikes[static_cast<std::size_t>(anySpot())];
                chosen.pitch = openHat;
                chosen.level = 'x';
                return true;
            }
            default:                                                // one cymbal between the beats is left out
                for (std::size_t k = 0; k < strikes.size(); ++k)
                    if (strikes[k].role == Role::time && strikes[k].step % stepsPerBeat_ != 0) spots.push_back(static_cast<int>(k));
                if (spots.empty()) return false;
                strikes.erase(strikes.begin() + anySpot());
                return true;
        }
    }

    // Replaces the end of the bar: two beats or a pulse, one beat in short bars and when there is little going on.
    void fill(std::vector<Strike>& strikes) {
        const int whole = 2 * stepsPerBeat_;
        int length = options_.density < 0.35 || 2 * whole > steps_ ? stepsPerBeat_ : whole;
        if (byPulse_) length = std::min(whole, steps_ - static_cast<int>(barPulses(options_.meter).back() / step_));
        if (2 * length > steps_) return;
        const auto& figures = fillFigures(groove_.fill, stepsPerBeat_);
        const auto& chosen = figures[static_cast<std::size_t>(dice_.below(static_cast<int>(figures.size())))];
        const int from = steps_ - length;
        std::erase_if(strikes, [&](const Strike& s) { return s.step >= from && !(chosen.keepKick && s.role == Role::kick); });
        for (const auto& [pitch, pattern] : chosen.lanes)
            for (int s = whole - length; s < whole; ++s)
                if (pattern[s] != '-') strikes.push_back({steps_ - whole + s, pattern[s], pitch, pitch == drum::kick ? Role::kick : pitch == hat ? Role::time : Role::back});
    }

    void emit(const Strike& s, Tick bar) {
        const int hits = s.level == 'd' ? 2 : s.level == 't' ? 3 : s.level == 'q' ? 4 : 1;
        const Tick part = step_ / hits;
        for (int i = 0; i < hits; ++i)                              // rolls swell towards the next step
            if (const Tick at = s.step * step_ + i * part; at < bar_)
                notes_.push_back(makeNote(s.pitch, options_.velocity * (hits == 1 ? levelOf(s.level) : 0.7 + 0.25 * i / (hits - 1)), bar + at, std::min({part, kTicks16th, bar_ - at})));
    }

    // Only the most important of simultaneous hits stays: kick, snare, then the rest.
    void keepOneVoice() {
        const auto rank = [](const Note& n) { return n.pitch == drum::kick ? 0 : n.pitch == snare || n.pitch == clap ? 1 : n.pitch == openHat ? 2 : 3; };
        std::stable_sort(notes_.begin(), notes_.end(), [&](const Note& a, const Note& b) { return a.start != b.start ? a.start < b.start : rank(a) < rank(b); });
        notes_.erase(std::unique(notes_.begin(), notes_.end(), [](const Note& a, const Note& b) { return a.start == b.start; }), notes_.end());
    }

    const DrumOptions options_;
    const Groove& groove_;
    const Tick bar_;
    const bool byPulse_;
    const int stepsPerBeat_;
    const Tick step_;
    const int steps_;
    const std::vector<int> beats_;
    Dice dice_;
    std::vector<Note> notes_;
};

}  // namespace

const std::vector<DrumGenreInfo>& drumGenres() {
    static const std::vector<DrumGenreInfo> genres = {
        {{"house", "House", "浩室", "Four on the floor, claps on two and four, open hats between the kicks.", "四四拍底鼓，二四拍拍手，开镲落在反拍。"}, 124, 0.15},
        {{"techno", "Techno", "科技舞曲", "A driving four on the floor with sixteenth hats and a low rumble.", "推进感强的四四拍底鼓，十六分踩镲与低频滚动。"}, 134, 0.0},
        {{"trance", "Trance", "出神", "Four on the floor with loud open hats on the offbeat.", "四四拍底鼓，反拍开镲明亮有力。"}, 138, 0.0},
        {{"disco", "Disco", "迪斯科", "Four on the floor with a live snare, open hats and tambourine.", "四四拍底鼓配真鼓军鼓、开镲与铃鼓。"}, 118, 0.0},
        {{"dnb", "Drum and bass", "鼓打贝斯", "A fast two-step with ghost notes on the snare.", "快速两步节奏，军鼓带幽灵音。"}, 174, 0.0},
        {{"breakbeat", "Breakbeat", "碎拍", "A chopped funk break in the manner of the Amen.", "类似 Amen 的切碎放克鼓点。"}, 136, 0.1},
        {{"uk_garage", "UK garage", "英式车库", "A shuffled two-step with skipping hats.", "带摇摆的两步节奏，踩镲跳跃。"}, 132, 0.45},
        {{"jersey_club", "Jersey club", "泽西俱乐部", "The bouncing five-kick pattern of Jersey club.", "标志性的五连底鼓弹跳节奏。"}, 140, 0.0},
        {{"trap", "Trap", "陷阱", "Half-time snare on three, sparse kicks and rolling hats.", "第三拍军鼓的半速感，稀疏底鼓与踩镲滚奏。"}, 142, 0.0},
        {{"hiphop", "Hip hop", "嘻哈", "Boom bap: syncopated kicks, a dry snare on two and four.", "Boom bap：切分底鼓，二四拍干脆的军鼓。"}, 90, 0.35},
        {{"lofi", "Lo-fi", "Lo-fi", "A soft and sleepy hip hop beat.", "柔和慵懒的嘻哈鼓点。"}, 78, 0.4},
        {{"reggaeton", "Reggaeton", "雷鬼顿", "The dembow: straight kicks against a syncopated snare.", "Dembow 节奏：平稳底鼓对切分军鼓。"}, 95, 0.0},
        {{"pop", "Pop", "流行", "A clean backbeat with a lightly syncopated kick.", "干净的二四拍，底鼓略带切分。"}, 112, 0.0},
        {{"kpop", "K-pop", "韩流", "A two-bar syncopated kick with layered claps and hat rolls.", "两小节一组的切分底鼓，叠加拍手与踩镲滚奏。"}, 122, 0.0},
        {{"ballad", "Ballad", "抒情慢歌", "A slow, sparse beat; a cross stick turns into a snare as it grows.", "缓慢稀疏的节奏，由边击逐渐过渡到军鼓。"}, 72, 0.0},
        {{"rock", "Rock", "摇滚", "Eighths on the hat, a big backbeat, tom fills.", "八分踩镲，厚重的二四拍与通鼓过门。"}, 120, 0.0},
        {{"metal", "Metal", "金属", "Galloping double kicks under quarter notes on the cymbal.", "双踩奔马底鼓，镲片打四分音符。"}, 160, 0.0},
        {{"funk", "Funk", "放克", "Sixteenth hats, a syncopated kick and ghost notes.", "十六分踩镲、切分底鼓与幽灵音。"}, 104, 0.1},
        {{"synthwave", "Synthwave", "合成器浪潮", "A straight 80s machine beat with tom fills.", "八十年代鼓机风格，配通鼓过门。"}, 100, 0.0},
        {{"chiptune", "Chiptune", "芯片音乐", "One hit at a time, like the noise channel of a game console.", "每次只响一个声音，如同游戏机的噪声通道。"}, 150, 0.0},
        {{"bossa", "Bossa nova", "波萨诺瓦", "A soft surdo-like kick under the clave on the rim.", "轻柔底鼓配边击的克拉维节奏。"}, 132, 0.0},
        {{"jazz", "Jazz swing", "爵士摇摆", "The swinging ride pattern, written in triplets, with light comping.", "以三连音写成的摇摆叮叮镲节奏，军鼓轻轻点缀。"}, 140, 0.0},
    };
    return genres;
}

std::optional<DrumGenre> findDrumGenre(std::string_view id) noexcept {
    const auto i = indexOf(drumGenres(), id);
    return i ? std::optional<DrumGenre>(static_cast<DrumGenre>(*i)) : std::nullopt;
}

std::vector<Note> drumNotes(const DrumOptions& options) { return DrumWriter(options).write(); }

std::vector<Note> euclidNotes(const std::vector<EuclidLane>& lanes, Tick length, Tick step) {
    std::vector<Note> notes;
    step = std::max<Tick>(1, step);
    for (const auto& lane : lanes) {
        const auto pattern = euclid(lane.hits, std::clamp(lane.steps, 1, 256), lane.rotation);
        std::size_t i = 0;
        for (Tick t = 0; t < length; t += step, i = (i + 1) % pattern.size())
            if (pattern[i]) notes.push_back(makeNote(lane.pitch, lane.velocity * (i == 0 ? 1.0 : 0.9), t, step));
    }
    tidy(notes, length);
    return notes;
}

}  // namespace bitlody::music
