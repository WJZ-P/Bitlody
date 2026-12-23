#pragma once
// Converts between musical time (ticks, bars) and real time (seconds) for one project state.
// Immutable after construction, so it can be shared between threads.
#include "core/Model.h"

namespace bitlody {

struct BarBeat {
    int bar = 1;          // 1-based, as shown to people
    int beat = 1;         // 1-based, in units of the meter's denominator
    int sixteenth = 1;    // 1-based within the beat
    Tick tick = 0;        // remainder within the sixteenth
};

class TempoMap {
public:
    TempoMap() : TempoMap(std::vector<TempoPoint>{{}}, std::vector<Meter>{{}}) {}
    explicit TempoMap(const Project& p) : TempoMap(p.tempo, p.meters) {}
    TempoMap(std::vector<TempoPoint> tempo, std::vector<Meter> meters);

    double bpmAt(double tick) const noexcept;
    double ticksToSeconds(double tick) const noexcept;
    double secondsToTicks(double seconds) const noexcept;

    Meter meterAt(Tick tick) const noexcept;
    Tick barLengthAt(Tick tick) const noexcept;
    int barIndexAt(Tick tick) const noexcept;        // 0-based bar containing tick (negative before the start)
    Tick barStart(int barIndex) const noexcept;      // 0-based
    BarBeat barBeatAt(Tick tick) const noexcept;
    // "9.2.3" (bar.beat.sixteenth). With ticks: "9.2.3.120".
    std::string format(Tick tick, bool withTicks = false) const;
    // Accepts "9", "9.2", "9.2.3", "9.2.3.120". Returns nullopt when malformed.
    std::optional<Tick> parse(std::string_view text) const noexcept;

private:
    struct Segment { double pos, seconds, bpm, endBpm, endPos; };   // endPos/endBpm only meaningful for ramps
    struct MeterSegment { Tick pos; int firstBar; int num, den; Tick bar; };
    std::vector<Segment> tempo_;
    std::vector<MeterSegment> meters_;
    const MeterSegment& meterSegment(Tick tick) const noexcept;
};

}  // namespace bitlody
