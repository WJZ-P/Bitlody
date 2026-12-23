#include "core/TempoMap.h"

namespace bitlody {

namespace {
constexpr double kSecondsPerTickAt1Bpm = 60.0 / static_cast<double>(kTicksPerBeat);
}

TempoMap::TempoMap(std::vector<TempoPoint> tempo, std::vector<Meter> meters) {
    if (tempo.empty()) tempo.push_back({});
    if (meters.empty()) meters.push_back({});

    double seconds = 0.0;
    for (std::size_t i = 0; i < tempo.size(); ++i) {
        const auto& p = tempo[i];
        const bool last = i + 1 == tempo.size();
        Segment s{static_cast<double>(p.pos), seconds, p.bpm, p.bpm, last ? 1e300 : static_cast<double>(tempo[i + 1].pos)};
        if (p.ramp && !last) s.endBpm = tempo[i + 1].bpm;
        tempo_.push_back(s);
        if (!last) seconds = ticksToSeconds(s.endPos);
    }

    int bar = 0;
    for (std::size_t i = 0; i < meters.size(); ++i) {
        const auto& m = meters[i];
        const Tick len = std::max<Tick>(1, kTicksPerBeat * 4 * m.num / m.den);
        if (i > 0) bar += static_cast<int>((m.pos - meters_.back().pos) / meters_.back().bar);
        meters_.push_back({m.pos, bar, m.num, m.den, len});
    }
}

double TempoMap::bpmAt(double tick) const noexcept {
    const auto it = std::upper_bound(tempo_.begin(), tempo_.end(), tick, [](double t, const Segment& s) { return t < s.pos; });
    const Segment& s = it == tempo_.begin() ? tempo_.front() : *(it - 1);
    if (s.endBpm == s.bpm || tick <= s.pos) return s.bpm;
    return s.bpm + (s.endBpm - s.bpm) * (tick - s.pos) / (s.endPos - s.pos);
}

double TempoMap::ticksToSeconds(double tick) const noexcept {
    const auto it = std::upper_bound(tempo_.begin(), tempo_.end(), tick, [](double t, const Segment& s) { return t < s.pos; });
    const Segment& s = it == tempo_.begin() ? tempo_.front() : *(it - 1);
    const double dt = tick - s.pos;
    if (s.endBpm == s.bpm || dt <= 0.0) return s.seconds + dt * kSecondsPerTickAt1Bpm / s.bpm;
    // bpm(t) = b0 + k t  ->  seconds = c / k * ln(bpm(t) / b0)
    const double k = (s.endBpm - s.bpm) / (s.endPos - s.pos);
    return s.seconds + kSecondsPerTickAt1Bpm / k * std::log((s.bpm + k * dt) / s.bpm);
}

double TempoMap::secondsToTicks(double seconds) const noexcept {
    const auto it = std::upper_bound(tempo_.begin(), tempo_.end(), seconds, [](double t, const Segment& s) { return t < s.seconds; });
    const Segment& s = it == tempo_.begin() ? tempo_.front() : *(it - 1);
    const double dt = seconds - s.seconds;
    if (s.endBpm == s.bpm || dt <= 0.0) return s.pos + dt * s.bpm / kSecondsPerTickAt1Bpm;
    const double k = (s.endBpm - s.bpm) / (s.endPos - s.pos);
    return s.pos + s.bpm * (std::exp(k * dt / kSecondsPerTickAt1Bpm) - 1.0) / k;
}

const TempoMap::MeterSegment& TempoMap::meterSegment(Tick tick) const noexcept {
    const auto it = std::upper_bound(meters_.begin(), meters_.end(), tick, [](Tick t, const MeterSegment& s) { return t < s.pos; });
    return it == meters_.begin() ? meters_.front() : *(it - 1);
}

Meter TempoMap::meterAt(Tick tick) const noexcept {
    const auto& s = meterSegment(tick);
    return {s.pos, s.num, s.den};
}

Tick TempoMap::barLengthAt(Tick tick) const noexcept { return meterSegment(tick).bar; }

int TempoMap::barIndexAt(Tick tick) const noexcept {
    const auto& s = meterSegment(tick);
    return s.firstBar + static_cast<int>(floorDiv(tick - s.pos, s.bar));
}

Tick TempoMap::barStart(int barIndex) const noexcept {
    const auto it = std::upper_bound(meters_.begin(), meters_.end(), barIndex, [](int b, const MeterSegment& s) { return b < s.firstBar; });
    const auto& s = it == meters_.begin() ? meters_.front() : *(it - 1);
    return s.pos + static_cast<Tick>(barIndex - s.firstBar) * s.bar;
}

BarBeat TempoMap::barBeatAt(Tick tick) const noexcept {
    const auto& s = meterSegment(tick);
    const Tick inBar = floorMod(tick - s.pos, s.bar);
    const Tick beatLen = kTicksPerBeat * 4 / s.den;
    BarBeat r;
    r.bar = s.firstBar + static_cast<int>(floorDiv(tick - s.pos, s.bar)) + 1;
    r.beat = static_cast<int>(inBar / beatLen) + 1;
    const Tick inBeat = inBar % beatLen;
    r.sixteenth = static_cast<int>(inBeat / kTicks16th) + 1;
    r.tick = inBeat % kTicks16th;
    return r;
}

std::string TempoMap::format(Tick tick, bool withTicks) const {
    const auto b = barBeatAt(tick);
    std::string s = std::to_string(b.bar) + "." + std::to_string(b.beat) + "." + std::to_string(b.sixteenth);
    if (withTicks) s += "." + std::to_string(b.tick);
    return s;
}

std::optional<Tick> TempoMap::parse(std::string_view text) const noexcept {
    long long part[4] = {1, 1, 1, 0};
    int n = 0;
    const char* p = text.data();
    const char* const end = p + text.size();
    while (p != end) {
        if (n == 4) return std::nullopt;
        const auto r = std::from_chars(p, end, part[n]);
        if (r.ec != std::errc()) return std::nullopt;
        ++n;
        p = r.ptr;
        if (p == end) break;
        if (*p != '.' || p + 1 == end) return std::nullopt;
        ++p;
    }
    if (n == 0 || part[0] < 1 || part[0] > 1000000 || part[1] < 1 || part[2] < 1 || part[3] < 0) return std::nullopt;
    const Tick bar = barStart(static_cast<int>(part[0] - 1));
    const Meter m = meterAt(bar);
    if (part[1] > m.num) return std::nullopt;
    return bar + (part[1] - 1) * (kTicksPerBeat * 4 / m.den) + (part[2] - 1) * kTicks16th + part[3];
}

}  // namespace bitlody
