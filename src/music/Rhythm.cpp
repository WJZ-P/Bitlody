#include "music/Rhythm.h"

#include <algorithm>
#include <cstddef>
#include <numeric>

namespace bitlody::music {

Tick barTicks(const Meter& meter) noexcept { return std::max(1, meter.num) * (4 * kTicksPerBeat) / std::max(1, meter.den); }

std::vector<Tick> barPulses(const Meter& meter) {
    const Tick bar = barTicks(meter);
    std::vector<Tick> out;
    if (meter.den < 8) {
        for (Tick t = 0; t < bar; t += kTicksPerBeat) out.push_back(t);
        return out;
    }
    const Tick unit = bar / std::max(1, meter.num);
    const int group = meter.num % 3 == 0 ? 3 : 2;
    int at = 0;
    do {
        out.push_back(at * unit);
        at += group;
    } while (at + group <= meter.num);
    return out;
}

double metricWeight(Tick inBar, const Meter& meter) {
    if (inBar == 0) return 1.0;
    const auto pulses = barPulses(meter);
    const auto next = std::upper_bound(pulses.begin(), pulses.end(), inBar);
    const Tick after = next == pulses.begin() ? 0 : inBar - *(next - 1);
    if (after == 0) return pulses.size() % 2 == 0 && inBar == pulses[pulses.size() / 2] ? 0.9 : 0.85;
    return after % (kTicksPerBeat / 2) == 0 ? 0.7 : after % kTicks16th == 0 ? 0.55 : 0.5;
}

std::vector<Tick> shareBar(Tick bar, const std::vector<Tick>& lengths) {
    const Tick given = std::accumulate(lengths.begin(), lengths.end(), Tick{0});
    const auto open = static_cast<Tick>(std::count(lengths.begin(), lengths.end(), Tick{0})), n = static_cast<Tick>(lengths.size());
    if (n == 0 || (open == 0 ? given != bar : given >= bar)) return {};
    std::vector<Tick> starts;
    if (open == n) {
        const bool even = bar % n == 0 && (bar / n) % kTicks16th == 0;
        const Tick grid = even ? 1 : n * kTicksPerBeat <= bar ? kTicksPerBeat : kTicks16th;
        for (Tick i = 0; i < n; ++i) starts.push_back(snapTickUp(bar * i / n, grid));
    } else {
        Tick at = 0;
        for (const Tick length : lengths) {
            starts.push_back(at);
            at += length > 0 ? length : (bar - given) / open;
        }
    }
    for (std::size_t i = 0; i < starts.size(); ++i)
        if (starts[i] >= (i + 1 < starts.size() ? starts[i + 1] : bar)) return {};
    return starts;
}

std::vector<bool> euclid(int hits, int steps, int rotation) {
    if (steps <= 0) return {};
    hits = std::clamp(hits, 0, steps);
    // Bjorklund's method: deal the rests out to the hits, then the leftover groups to the others, until at most one
    // group is left over.
    std::vector<std::vector<bool>> groups(static_cast<std::size_t>(hits), {true}), left(static_cast<std::size_t>(steps - hits), {false});
    while (left.size() > 1 && !groups.empty()) {
        const std::size_t n = std::min(groups.size(), left.size());
        auto& longer = groups.size() > n ? groups : left;
        std::vector<std::vector<bool>> rest(longer.begin() + static_cast<std::ptrdiff_t>(n), longer.end());
        for (std::size_t i = 0; i < n; ++i) groups[i].insert(groups[i].end(), left[i].begin(), left[i].end());
        groups.resize(n);
        left = std::move(rest);
    }
    std::vector<bool> out;
    for (const auto* part : {&groups, &left})
        for (const auto& g : *part) out.insert(out.end(), g.begin(), g.end());
    std::rotate(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(floorMod(rotation, steps)), out.end());
    return out;
}

std::optional<std::int64_t> takeDecimal(std::string_view& text) noexcept {
    const auto digit = [&](std::size_t i) { return i < text.size() && text[i] >= '0' && text[i] <= '9'; };
    std::size_t i = 0;
    std::int64_t whole = 0, part = 0;
    if (!digit(0) && !(text.substr(0, 1) == "." && digit(1))) return std::nullopt;
    for (; digit(i); ++i) {
        whole = whole * 10 + (text[i] - '0');
        if (whole > kMillion) return std::nullopt;
    }
    if (i < text.size() && text[i] == '.' && digit(i + 1)) {
        ++i;
        for (std::int64_t place = kMillion / 10; digit(i); ++i, place /= 10) part += (text[i] - '0') * place;
    }
    text.remove_prefix(i);
    return whole * kMillion + part;
}

std::optional<Tick> takeBeats(std::string_view& text) noexcept {
    const auto beats = takeDecimal(text);
    return beats ? std::optional<Tick>((*beats * kTicksPerBeat + kMillion / 2) / kMillion) : std::nullopt;
}

}  // namespace bitlody::music
