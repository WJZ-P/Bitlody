#pragma once
// Saturation that thickens a sound without the harsh tones of aliasing, even on high notes and at full drive.
//
// The curve is x / sqrt(1 + x * x). What it creates beyond the range of the output is kept from folding back
// in two ways: it runs at twice the sample rate, and instead of the curve at each sample it returns the mean
// of the curve on the way there from the sample before. For this curve that mean is simply
// (a + b) / (S(a) + S(b)) with S(x) = sqrt(1 + x * x). A saw at 2 kHz with full drive aliases at -61 dB that
// way, compared to -30 dB for the curve alone.
//
//     every stretch:  saturator.process(left, rightOrNull, n, in, out);      // gain in front of and behind the curve
#include "devices/analog/Common.h"
#include "devices/analog/Simd.h"

#include <array>

namespace bitlody::analog {

class Saturator {
public:
    void reset() noexcept {
        up_.reset();
        down_.reset();
        last_ = F4::all(0.0f);
        lastRoot_ = F4::all(1.0f);
    }

    // `right` is null for a mono sound; then the right side follows the left one and is ready for a change to stereo.
    void process(float* left, float* right, int n, Ramp& in, Ramp& out) noexcept {
        HalfBand up = up_, down = down_;
        F4 last = last_, lastRoot = lastRoot_;
        const F4 one = F4::all(1.0f);
        for (int i = 0; i < n; ++i) {
            const F4 u = F4::all(in.next()) * up.run(F4::pair(left[i], right ? right[i] : left[i]));       // two samples of each side
            const F4 root = squareRoot(mulAdd(u, u, one));
            const F4 y = F4::all(out.next()) * (u + shifted(last, u)) / (root + shifted(lastRoot, root));
            last = u;
            lastRoot = root;
            const StereoSum sum = sumOfHalves(down.run(shifted(y, y)));         // this filter wants the later sample first
            left[i] = 0.5f * sum.left;
            if (right) right[i] = 0.5f * sum.right;
        }
        up_ = up;
        down_ = down;
        last_ = last;
        lastRoot_ = lastRoot;
    }

    void flushDenormals() noexcept {
        up_.flush();
        down_.flush();
    }

private:
    // Half of a filter that separates the lower half of the doubled range from the upper one: flat to 22 kHz
    // and 65 dB down from 28 kHz at 48 kHz. It consists of two chains of all-pass filters: lanes 0 and 1 are
    // left and right of the first chain, 2 and 3 of the second.
    struct HalfBand {
        std::array<F4, 3> z;        // what went into the first filters, between them and out of the second ones

        void reset() noexcept { z.fill(F4::all(0.0f)); }
        F4 run(F4 x) noexcept {
            const F4 first = F4::pairs(0.0897204f, 0.3109798f), second = F4::pairs(0.5774201f, 0.8507044f);
            const F4 a = mulAdd(first, x - z[1], z[0]), b = mulAdd(second, a - z[2], z[1]);
            z = {x, a, b};
            return b;
        }
        void flush() noexcept {
            for (F4& v : z) {
                std::array<float, 4> lane;
                v.store(lane.data());
                for (float& x : lane) x = std::abs(x) < 1.0e-15f ? 0.0f : x;
                v = F4::load(lane.data());
            }
        }
    };

    HalfBand up_{}, down_{};
    F4 last_ = F4::all(0.0f), lastRoot_ = F4::all(1.0f);
};

}  // namespace bitlody::analog
