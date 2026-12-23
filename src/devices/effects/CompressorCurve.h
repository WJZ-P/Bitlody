#pragma once
// The static curve of the compressor, shared by the processor and the display:
//
//     const CompressorCurve curve{threshold, ratio, knee};
//     outputDb = inputDb - compressorReductionDb(curve, inputDb) + makeup
#include <algorithm>

namespace bitlody {

struct CompressorCurve {
    double threshold = -18.0;   // dB
    double ratio = 4.0;         // 1 = no compression
    double knee = 6.0;          // dB, width of the soft transition around the threshold
};

// How much a steady signal of this level is turned down, in dB (>= 0).
inline double compressorReductionDb(const CompressorCurve& c, double inputDb) noexcept {
    const double slope = 1.0 - 1.0 / std::max(1.0, c.ratio), over = inputDb - c.threshold;
    if (2.0 * over <= -c.knee) return 0.0;
    if (2.0 * over >= c.knee) return slope * over;
    const double into = over + 0.5 * c.knee;
    return slope * into * into / (2.0 * c.knee);
}

// Makeup gain that "auto_makeup" adds: half of what a full-scale signal would lose.
inline double compressorAutoMakeupDb(const CompressorCurve& c) noexcept { return 0.5 * compressorReductionDb(c, 0.0); }

}  // namespace bitlody
