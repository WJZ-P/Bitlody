#include "dsp/Analysis.h"

#include "core/Music.h"
#include "dsp/Fft.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace bitlody::dsp {

namespace {

constexpr double kPiD = std::numbers::pi;
constexpr double kMaxSample = 1.0e6;                // +120 dB: anything beyond is not audio but a broken device
constexpr double kLowestHz = 10.0;
constexpr double kShortest = 0.01;                  // seconds; finer lists of loudness values or pauses are of no use, but could get huge
constexpr int kMaxColumns = 16384, kMaxRows = 4096;

std::size_t idx(std::int64_t i) noexcept { return static_cast<std::size_t>(i); }

double powerToDb(double power) noexcept { return power <= 0.0 ? kSilenceDb : std::max(kSilenceDb, 10.0 * std::log10(power)); }

// Power of two closest to a duration.
int frameSize(double seconds, double sampleRate) noexcept {
    int n = 64;
    while (n < 65536 && n * std::numbers::sqrt2 < seconds * sampleRate) n *= 2;
    return n;
}

// Copies `size` samples from `start`, which may lie outside the audio; what is missing becomes 0.
void copyFrame(const std::vector<float>& x, std::int64_t frames, std::int64_t start, int size, float* out) noexcept {
    const std::int64_t from = std::clamp<std::int64_t>(-start, 0, size);
    const std::int64_t to = std::clamp<std::int64_t>(frames - start, from, size);
    std::fill(out, out + from, 0.0f);
    std::copy(x.data() + start + from, x.data() + start + to, out + from);
    std::fill(out + to, out + size, 0.0f);
}

using Channels = std::vector<std::vector<float>>;

// How many frames there are to measure: as many as every channel has, none at a nonsensical sample rate.
std::int64_t framesOf(const AudioData& audio) noexcept {
    std::int64_t frames = audio.sampleRate >= 1000.0 && audio.sampleRate <= 1.0e7 ? audio.frames() : 0;
    for (const auto& c : audio.channels) frames = std::min(frames, static_cast<std::int64_t>(c.size()));
    return frames;
}

bool isBroken(float v) noexcept { return !(std::abs(v) <= static_cast<float>(kMaxSample)); }

// Broken samples would spoil every sum they are part of. Returns the audio as it is when there are none, otherwise
// `copy`, in which they are 0.
const Channels& withoutBroken(const AudioData& audio, Channels& copy) {
    if (std::none_of(audio.channels.begin(), audio.channels.end(), [](const auto& c) { return std::any_of(c.begin(), c.end(), isBroken); })) return audio.channels;
    copy = audio.channels;
    for (auto& c : copy) std::replace_if(c.begin(), c.end(), isBroken, 0.0f);
    return copy;
}

// --------------------------------------------------------------------------------------- loudness
// The K weighting of BS.1770: a high shelf for the head and a high-pass for the ear. The standard lists
// coefficients for 48 kHz only; these formulas give the same ones there and fitting ones elsewhere.
class KWeighting {
public:
    explicit KWeighting(double sampleRate) noexcept {
        const double shelfHz = std::min(1681.974450955533, 0.45 * sampleRate), shelfQ = 0.7071752369554196;
        const double k = std::tan(kPiD * shelfHz / sampleRate);
        const double high = std::pow(10.0, 3.999843853973347 / 20.0), band = std::pow(high, 0.4996667741545416);
        const double a0 = 1.0 + k / shelfQ + k * k;
        b0_ = (high + band * k / shelfQ + k * k) / a0;
        b1_ = 2.0 * (k * k - high) / a0;
        b2_ = (high - band * k / shelfQ + k * k) / a0;
        a1_ = 2.0 * (k * k - 1.0) / a0;
        a2_ = (1.0 - k / shelfQ + k * k) / a0;

        const double q = 0.5003270373238773, h = std::tan(kPiD * 38.13547087602444 / sampleRate);
        const double c0 = 1.0 + h / q + h * h;
        c1_ = 2.0 * (h * h - 1.0) / c0;
        c2_ = (1.0 - h / q + h * h) / c0;
    }
    double process(double x) noexcept {
        const double y = b0_ * x + s1_;
        s1_ = b1_ * x - a1_ * y + s2_;
        s2_ = b2_ * x - a2_ * y;
        const double z = y + h1_;
        h1_ = -2.0 * y - c1_ * z + h2_;
        h2_ = y - c2_ * z;
        return z;
    }
    // Called now and then: a filter that decays for long becomes very slow once its state is denormal.
    void flush() noexcept {
        for (double* s : {&s1_, &s2_, &h1_, &h2_})
            if (std::abs(*s) < 1.0e-30) *s = 0.0;
    }

private:
    double b0_ = 1, b1_ = 0, b2_ = 0, a1_ = 0, a2_ = 0, c1_ = 0, c2_ = 0;
    double s1_ = 0, s2_ = 0, h1_ = 0, h2_ = 0;
};

// Energy of consecutive slices of the signal, all `length` frames long (not necessarily a whole number).
class Slices {
public:
    Slices(double length, std::int64_t frames) : length_(length), frames_(frames) {
        if (length_ > 0.0) sums_.resize(idx(static_cast<std::int64_t>(std::ceil(static_cast<double>(frames) / length_ - 1.0e-9))), 0.0);
    }
    std::int64_t count() const noexcept { return static_cast<std::int64_t>(sums_.size()); }
    std::int64_t edge(std::int64_t i) const noexcept { return std::min(frames_, static_cast<std::int64_t>(std::llround(length_ * static_cast<double>(i)))); }
    double& operator[](std::int64_t i) noexcept { return sums_[idx(i)]; }
    // Mean energy per frame of the slices [from, to).
    double mean(std::int64_t from, std::int64_t to) const noexcept {
        double sum = 0.0;
        for (std::int64_t i = from; i < to; ++i) sum += sums_[idx(i)];
        return sum / static_cast<double>(std::max<std::int64_t>(1, edge(to) - edge(from)));
    }

private:
    double length_;
    std::int64_t frames_;
    std::vector<double> sums_;
};

double lufs(double energy) noexcept { return energy <= 0.0 ? kSilenceDb : std::max(kSilenceDb, -0.691 + 10.0 * std::log10(energy)); }

double meanAbove(const std::vector<double>& values, double threshold) noexcept {
    double sum = 0.0;
    int n = 0;
    for (const double v : values)
        if (v > threshold) {
            sum += v;
            ++n;
        }
    return n > 0 ? sum / n : 0.0;
}

void measureLoudness(const Channels& channels, std::int64_t frames, double interval, AudioReport& report) {
    const double sampleRate = report.sampleRate;
    Slices tenths(0.1 * sampleRate, frames), intervals(interval > 0.0 ? std::max(kShortest, interval) * sampleRate : 0.0, frames);
    for (const auto& x : channels) {
        KWeighting filter(sampleRate);
        std::int64_t frame = 0, current = 0;        // current: the interval the frame lies in
        for (std::int64_t i = 0; i < tenths.count(); ++i) {
            const std::int64_t end = tenths.edge(i + 1);
            while (frame < end) {
                while (current + 1 < intervals.count() && frame >= intervals.edge(current + 1)) ++current;
                const std::int64_t stop = current + 1 < intervals.count() ? std::min(end, intervals.edge(current + 1)) : end;
                double sum = 0.0;
                for (; frame < stop; ++frame) {
                    const double y = filter.process(x[idx(frame)]);
                    sum += y * y;
                }
                tenths[i] += sum;
                if (intervals.count() > 0) intervals[current] += sum;
            }
            filter.flush();
        }
    }

    // Windows of 0.4 s and 3 s that advance by 0.1 s. Only complete ones count, unless there is none.
    const auto complete = static_cast<std::int64_t>(static_cast<double>(frames) / (0.1 * sampleRate) + 1.0e-9);
    const auto windows = [&](std::int64_t size) {
        std::vector<double> energy;
        for (std::int64_t i = 0; i + size <= complete; ++i) energy.push_back(tenths.mean(i, i + size));
        if (energy.empty()) energy.push_back(tenths.mean(0, tenths.count()));
        return energy;
    };
    const auto momentary = windows(4), shortTerm = windows(30);
    report.maxMomentaryLufs = lufs(*std::max_element(momentary.begin(), momentary.end()));
    report.maxShortTermLufs = lufs(*std::max_element(shortTerm.begin(), shortTerm.end()));

    static const double absoluteGate = std::pow(10.0, (-70.0 + 0.691) / 10.0);
    report.integratedLufs = lufs(meanAbove(momentary, std::max(absoluteGate, 0.1 * meanAbove(momentary, absoluteGate))));

    if (complete >= 30) {
        const double gate = std::max(absoluteGate, 0.01 * meanAbove(shortTerm, absoluteGate));
        std::vector<double> levels;
        for (const double e : shortTerm)
            if (e > gate) levels.push_back(lufs(e));
        std::sort(levels.begin(), levels.end());
        if (!levels.empty()) {
            const auto percentile = [&](double p) { return levels[static_cast<std::size_t>(std::llround(static_cast<double>(levels.size() - 1) * p))]; };
            report.loudnessRange = percentile(0.95) - percentile(0.10);
        }
    }

    for (std::int64_t i = 0; i < intervals.count(); ++i) {
        // A sliver at the end would read arbitrarily low.
        const bool sliver = i > 0 && frames - intervals.edge(i) < (intervals.edge(1) - intervals.edge(0)) / 10;
        if (!sliver) report.loudnessOverTime.push_back(lufs(intervals.mean(i, i + 1)));
    }
}

// ----------------------------------------------------------------------------------------- levels
// Highest value of the continuous signal, estimated at 4 times the sample rate. The three points between two
// samples come from a windowed sinc with 32 samples on each side combined.
double truePeak(const Channels& channels, std::int64_t frames, double samplePeak) {
    constexpr int kTaps = 32, kBlock = 64;
    std::array<std::array<float, kTaps>, 3> kernel{};
    float gain = 0.0f;                              // largest possible ratio between an output and the inputs around it
    const auto bessel = [](double x) {
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 30; ++k) {
            term *= x * x / (4.0 * k * k);
            sum += term;
        }
        return sum;
    };
    for (int phase = 0; phase < 3; ++phase) {
        double sum = 0.0;
        std::array<double, kTaps> h{};
        for (int k = 0; k < kTaps; ++k) {
            const double t = k - (kTaps / 2 - 1) - 0.25 * (phase + 1), edge = t / (kTaps / 2);
            h[idx(k)] = std::sin(kPiD * t) / (kPiD * t) * bessel(5.65 * std::sqrt(std::max(0.0, 1.0 - edge * edge)));
            sum += h[idx(k)];
        }
        float absolute = 0.0f;
        for (int k = 0; k < kTaps; ++k) {
            kernel[idx(phase)][idx(k)] = static_cast<float>(h[idx(k)] / sum);
            absolute += std::abs(kernel[idx(phase)][idx(k)]);
        }
        gain = std::max(gain, absolute);
    }

    auto peak = static_cast<float>(samplePeak);
    std::array<float, kBlock + kTaps> window{};
    for (const auto& x : channels)
        // Also covers what the filter rings on after the last and before the first sample.
        for (std::int64_t start = -kTaps; start < frames; start += kBlock) {
            copyFrame(x, frames, start, kBlock + kTaps, window.data());
            float loudest = 0.0f;
            for (const float v : window) loudest = std::max(loudest, std::abs(v));
            if (loudest * gain <= peak) continue;   // cannot reach the peak found so far
            for (const auto& h : kernel)
                for (std::size_t i = 0; i < kBlock; ++i) {
                    float y = 0.0f;
                    for (std::size_t k = 0; k < kTaps; ++k) y += h[k] * window[i + k];
                    peak = std::max(peak, std::abs(y));
                }
        }
    return peak;
}

void measureLevels(const Channels& channels, std::int64_t frames, AudioReport& report) {
    constexpr float kFullScale = 0.9999f;           // the largest value of 16-bit audio is a little below 1
    double peak = 0.0, energy = 0.0;
    for (const auto& x : channels) {
        double sum = 0.0;
        std::int64_t run = 0;
        for (std::int64_t i = 0; i < frames; ++i) {
            const float v = x[idx(i)];
            sum += v;
            energy += static_cast<double>(v) * v;
            peak = std::max(peak, static_cast<double>(std::abs(v)));
            if (std::abs(v) > 1.0f) {
                ++report.clippedSamples;
                run = 0;
            } else if (std::abs(v) >= kFullScale) {
                run = run > 0 && v == x[idx(i - 1)] ? run + 1 : 1;
                report.clippedSamples += run == 3 ? 3 : run > 3 ? 1 : 0;
            } else {
                run = 0;
            }
        }
        const double mean = sum / static_cast<double>(frames);
        if (std::abs(mean) > std::abs(report.dcOffset)) report.dcOffset = mean;
    }
    const double rms = std::sqrt(energy / static_cast<double>(frames) / static_cast<double>(channels.size()));
    report.samplePeakDb = gainToDb(peak);
    report.truePeakDb = gainToDb(truePeak(channels, frames, peak));
    report.rmsDb = gainToDb(rms);
    report.crestDb = rms > 0.0 ? 20.0 * std::log10(peak / rms) : 0.0;

    if (channels.size() >= 2) {
        double ll = 0.0, rr = 0.0, lr = 0.0;
        for (std::int64_t i = 0; i < frames; ++i) {
            const double l = channels[0][idx(i)], r = channels[1][idx(i)];
            ll += l * l;
            rr += r * r;
            lr += l * r;
        }
        if (ll + rr > 0.0) {
            report.correlation = ll > 0.0 && rr > 0.0 ? std::clamp(lr / std::sqrt(ll * rr), -1.0, 1.0) : 0.0;
            report.width = std::clamp(0.5 - lr / (ll + rr), 0.0, 1.0);
            report.balanceDb = std::clamp(powerToDb(rr / static_cast<double>(frames)) - powerToDb(ll / static_cast<double>(frames)), kSilenceDb, -kSilenceDb);
        }
    }
}

void findSilence(const Channels& channels, std::int64_t frames, const AnalysisOptions& options, AudioReport& report) {
    const auto threshold = static_cast<float>(dbToGain(options.silenceDb));
    const double sampleRate = report.sampleRate;
    std::int64_t last = -1;                         // latest frame that was not silent
    for (std::int64_t i = 0; i < frames; ++i) {
        bool loud = false;
        for (const auto& x : channels) loud = loud || std::abs(x[idx(i)]) > threshold;
        if (!loud) continue;
        const TimeRange pause{static_cast<double>(last + 1) / sampleRate, static_cast<double>(i) / sampleRate};
        if (last < 0) report.leadingSilence = pause.end;
        else if (i - last > 1 && pause.end - pause.start >= std::max(kShortest, options.minGapSeconds)) report.gaps.push_back(pause);
        last = i;
    }
    if (last < 0) report.leadingSilence = report.seconds;
    else report.trailingSilence = static_cast<double>(frames - 1 - last) / sampleRate;
}

// --------------------------------------------------------------------------------- tone and harmony
// A sounding note, as far as it can be seen in the spectrum: fractional MIDI pitch and how much it counts.
struct Partial {
    double pitch, weight;
};

struct Peak {
    double hz, amplitude;
};

// Turns the peaks of one frame, from low to high, into notes. Overtones would otherwise add notes nobody plays
// (the third one is a fifth, the fifth one a major third), so each note takes away what the overtones of a bright
// sound would have at the peaks above it. Below 55 Hz kick drums outweigh the bass, so nothing counts there.
void addPartials(std::vector<Peak>& peaks, std::vector<Partial>& partials) {
    for (std::size_t i = 0; i < peaks.size(); ++i) {
        const double full = peaks[i].amplitude;
        for (std::size_t k = 0; k < i; ++k) {
            const double ratio = peaks[i].hz / peaks[k].hz, overtone = std::round(ratio);
            if (overtone > 1.0 && std::abs(ratio / overtone - 1.0) < 0.012) peaks[i].amplitude -= peaks[k].amplitude / overtone;
        }
        if (peaks[i].amplitude < 0.1 * full) peaks[i].amplitude = 0.0;
        else if (peaks[i].hz > 55.0) partials.push_back({69.0 + 12.0 * std::log2(peaks[i].hz / 440.0), std::sqrt(peaks[i].amplitude)});
    }
}

void measureTone(const Channels& channels, std::int64_t frames, AudioReport& report, std::vector<Partial>* partials) {
    Fft fft(frameSize(0.17, report.sampleRate));
    const int size = fft.size(), bins = fft.bins();
    const double binHz = fft.binHz(report.sampleRate);
    std::vector<float> frame(idx(size)), magnitude(idx(bins)), together(idx(bins));
    std::vector<double> power(idx(bins), 0.0), amplitude(idx(bins), 0.0);
    std::vector<Peak> peaks;
    const int firstPeak = std::max(2, static_cast<int>(std::ceil(36.0 / binHz))), lastPeak = std::min(bins - 2, static_cast<int>(2100.0 / binHz));

    // With four windows over every sample, each part of the file counts exactly the same.
    for (std::int64_t start = size / 4 - size; start < frames; start += size / 4) {
        std::fill(together.begin(), together.end(), 0.0f);
        for (const auto& x : channels) {
            copyFrame(x, frames, start, size, frame.data());
            fft.spectrum(frame.data(), magnitude.data());
            for (std::size_t k = 0; k < magnitude.size(); ++k) together[k] += magnitude[k] * magnitude[k];
        }
        float loudest = 0.0f;
        for (std::size_t k = 0; k < together.size(); ++k) {
            power[k] += together[k];
            together[k] = std::sqrt(together[k]);
            amplitude[k] += together[k];
        }
        if (partials == nullptr) continue;

        for (int k = firstPeak; k <= lastPeak; ++k) loudest = std::max(loudest, together[idx(k)]);
        const float threshold = std::max(1.0e-4f, loudest * 0.02f);
        peaks.clear();
        for (int k = firstPeak; k <= lastPeak; ++k) {
            const float a = together[idx(k - 1)], b = together[idx(k)], c = together[idx(k + 1)];
            if (b < threshold || b <= a || b < c) continue;
            // The logarithm of a windowed sine is close to a parabola, whose top gives the true frequency.
            const double la = std::log(std::max(a, 1.0e-12f)), lb = std::log(b), lc = std::log(std::max(c, 1.0e-12f));
            const double bend = la - 2.0 * lb + lc;
            const double hz = (k + (bend < 0.0 ? std::clamp(0.5 * (la - lc) / bend, -0.5, 0.5) : 0.0)) * binHz;
            peaks.push_back({hz, static_cast<double>(b)});
        }
        addPartials(peaks, *partials);
    }

    report.bandDb.fill(kSilenceDb);
    std::array<double, kNumBands> energy{};
    double total = 0.0, weighted = 0.0, weights = 0.0;
    for (int k = 1; k < bins; ++k) {
        const double hz = k * binHz;
        if (hz < kLowestHz) continue;
        for (std::size_t b = 0; b < kNumBands; ++b)
            if (hz >= kFrequencyBands[b].lowHz && hz < kFrequencyBands[b].highHz) energy[b] += power[idx(k)];
        total += power[idx(k)];
        weighted += hz * amplitude[idx(k)];
        weights += amplitude[idx(k)];
    }
    if (total <= 0.0) return;
    for (std::size_t b = 0; b < kNumBands; ++b) report.bandDb[b] = powerToDb(energy[b] / total);
    report.centroidHz = weighted / weights;

    // A straight line through the energy density in third octaves.
    std::vector<std::pair<double, double>> points;  // octave, dB
    double loudest = -1.0e9;
    for (double hz = 50.0; hz < std::min(10000.0, 0.4 * report.sampleRate); hz *= std::exp2(1.0 / 3.0)) {
        const int from = std::max(1, static_cast<int>(std::ceil(hz / binHz))), to = std::min(bins, static_cast<int>(std::ceil(hz * std::exp2(1.0 / 3.0) / binHz)));
        double sum = 0.0;
        for (int k = from; k < to; ++k) sum += power[idx(k)];
        if (to <= from) continue;
        points.emplace_back(std::log2(hz), 10.0 * std::log10(sum / (to - from) + 1.0e-30));
        loudest = std::max(loudest, points.back().second);
    }
    double meanX = 0.0, meanY = 0.0, xx = 0.0, xy = 0.0;
    for (auto& [octave, db] : points) {
        db = std::max(db, loudest - 80.0);          // empty bands must not tip the line over
        meanX += octave / static_cast<double>(points.size());
        meanY += db / static_cast<double>(points.size());
    }
    for (const auto& [octave, db] : points) {
        xx += (octave - meanX) * (octave - meanX);
        xy += (octave - meanX) * (db - meanY);
    }
    if (xx > 0.0) report.slopeDbPerOctave = xy / xx;
}

double correlate(const std::array<double, 12>& a, const std::array<double, 12>& b, int shift) noexcept {
    double ma = 0.0, mb = 0.0;
    for (int i = 0; i < 12; ++i) {
        ma += a[idx(i)] / 12.0;
        mb += b[idx(i)] / 12.0;
    }
    double ab = 0.0, aa = 0.0, bb = 0.0;
    for (int i = 0; i < 12; ++i) {
        const double x = a[idx((i + shift) % 12)] - ma, y = b[idx(i)] - mb;
        ab += x * y;
        aa += x * x;
        bb += y * y;
    }
    return aa > 0.0 && bb > 0.0 ? ab / std::sqrt(aa * bb) : 0.0;
}

void measureHarmony(const std::vector<Partial>& partials, AudioReport& report) {
    double re = 0.0, im = 0.0, all = 0.0;
    for (const auto& p : partials) {
        re += p.weight * std::cos(2.0 * kPiD * p.pitch);
        im += p.weight * std::sin(2.0 * kPiD * p.pitch);
        all += p.weight;
    }
    if (all <= 0.0) return;
    const double tuning = std::atan2(im, re) / (2.0 * kPiD);
    report.tuningCents = 100.0 * tuning;

    std::array<double, 12> chroma{};
    for (const auto& p : partials) {
        const double pitch = p.pitch - tuning, nearest = std::round(pitch), off = pitch - nearest;
        // Partials between two semitones belong to noise more than to notes.
        const double fit = std::exp(-0.5 * off * off / (0.2 * 0.2));
        chroma[idx(floorMod(static_cast<Tick>(nearest), 12))] += p.weight * fit;
    }
    const double strongest = *std::max_element(chroma.begin(), chroma.end());
    if (strongest <= 0.0) return;
    for (auto& c : chroma) c /= strongest;
    report.chroma = chroma;

    // Key profiles of Ibrahim Sha'ath (KeyFinder), made for popular and electronic music. The third one is the
    // minor profile for songs that use the major dominant (E7 in A minor).
    static constexpr std::array<double, 12> profiles[3] = {
        {6.6, 2.0, 3.5, 2.3, 4.6, 4.0, 2.5, 5.2, 2.4, 3.7, 2.3, 3.4},
        {6.5, 2.7, 3.5, 5.4, 2.6, 3.5, 2.5, 5.2, 4.0, 2.7, 4.3, 3.2},
        {6.5, 2.7, 3.5, 5.4, 2.6, 3.5, 2.5, 5.2, 4.0, 2.7, 3.2, 4.3}};
    double best = -2.0, second = -2.0;
    for (int root = 0; root < 12; ++root)
        for (const bool isMinor : {false, true}) {
            const double score = isMinor ? std::max(correlate(chroma, profiles[1], root), correlate(chroma, profiles[2], root)) : correlate(chroma, profiles[0], root);
            if (score > best) {
                second = best;
                best = score;
                report.key.root = root;
                report.key.scale = isMinor ? "minor" : "major";
            } else {
                second = std::max(second, score);
            }
        }

    // A key shows in how the notes are chosen: several different ones, and few outside the scale.
    double inside = 0.0, total = 0.0;
    int different = 0;
    for (int i = 0; i < 12; ++i) {
        total += chroma[idx(i)];
        if (!inScale(i, report.key.root, report.key.scale)) continue;
        inside += chroma[idx(i)];
        different += chroma[idx(i)] > 0.2 ? 1 : 0;
    }
    const double clarity = std::clamp((inside / total - 7.0 / 12.0) * 12.0 / 5.0, 0.0, 1.0), variety = std::clamp((different - 1) / 3.0, 0.0, 1.0);
    report.keyConfidence = clarity * variety * std::clamp(0.5 + 5.0 * (best - second), 0.0, 1.0);
}

// ----------------------------------------------------------------------------------------- rhythm
constexpr double kOnsetRate = 200.0;                // values of the onset curve per second
constexpr double kOnsetFrame = 0.04;                // seconds; long enough to hold a cycle of the lowest bass notes, whose pulses are not onsets

// How much new energy appears at each moment: the sum over frequency bands of the rise in log level. Comparing
// with the loudest neighbouring band keeps vibrato and glides from counting as new notes (Boeck, "SuperFlux").
std::vector<double> onsetCurve(const Channels& channels, std::int64_t frames, double sampleRate) {
    Fft fft(frameSize(kOnsetFrame, sampleRate));
    const double binHz = fft.binHz(sampleRate), top = std::min(16000.0, 0.45 * sampleRate);
    std::vector<int> edges{1};
    for (double hz = 40.0; hz < top; hz *= std::exp2(1.0 / 3.0)) edges.push_back(std::max(edges.back() + 1, static_cast<int>(std::lround(hz / binHz))));
    while (edges.size() > 2 && edges.back() > fft.bins()) edges.pop_back();
    const std::size_t bands = edges.size() - 1;

    const auto count = static_cast<std::int64_t>(static_cast<double>(frames) / sampleRate * kOnsetRate) + 1;
    std::vector<float> level(idx(count) * bands, 0.0f), frame(idx(fft.size())), magnitude(idx(fft.bins())), sum(idx(fft.bins()));
    float loudest = 0.0f;
    for (std::int64_t t = 0; t < count; ++t) {
        const std::int64_t centre = std::llround(static_cast<double>(t) * sampleRate / kOnsetRate);
        std::fill(sum.begin(), sum.end(), 0.0f);
        for (const auto& x : channels) {
            copyFrame(x, frames, centre - fft.size() / 2, fft.size(), frame.data());
            fft.spectrum(frame.data(), magnitude.data());
            for (std::size_t k = 0; k < sum.size(); ++k) sum[k] += magnitude[k];
        }
        for (std::size_t b = 0; b < bands; ++b) {
            float v = 0.0f;
            for (int k = edges[b]; k < edges[b + 1]; ++k) v += sum[idx(k)];
            v /= static_cast<float>(edges[b + 1] - edges[b]);
            level[idx(t) * bands + b] = v;
            loudest = std::max(loudest, v);
        }
    }
    std::vector<double> curve(idx(count), 0.0);
    if (loudest < 1.0e-5f) return curve;
    for (auto& v : level) v = std::log1p(1000.0f * v / loudest);
    constexpr std::int64_t kLag = 4;
    // The last frames see the audio break off, which looks like a click.
    for (std::int64_t t = 0; t < count - kLag; ++t) {
        double rise = 0.0;
        for (std::size_t b = 0; b < bands; ++b) {
            float before = 0.0f;
            if (t >= kLag) {
                const float* row = level.data() + idx(t - kLag) * bands;
                before = std::max({row[b], b > 0 ? row[b - 1] : 0.0f, b + 1 < bands ? row[b + 1] : 0.0f});
            }
            rise += std::max(0.0f, level[idx(t) * bands + b] - before);
        }
        curve[idx(t)] = rise / static_cast<double>(bands);
    }
    return curve;
}

// Where a sound really sets in near `time`, and by how much it gets louder there.
struct Attack {
    double time = 0.0;
    double rise = 0.0;                              // 0 = no louder than before, 1 = out of silence
};

// Finds the steepest rise of the level around `time`, within about a millisecond. Differences between samples
// stand in for the signal, so that a sustained bass, whose level swings within each cycle, cannot win against
// the attack of a hat.
Attack findAttack(const Channels& channels, std::int64_t frames, double sampleRate, double time) {
    constexpr int kBefore = 28, kAfter = 36, kWindow = 6;       // milliseconds; the onset curve tends to be early
    const auto edge = [&](int ms) { return std::llround((time + 0.001 * ms) * sampleRate); };
    std::array<double, kBefore + kAfter> energy{};
    for (int i = 0; i < kBefore + kAfter; ++i) {
        const std::int64_t from = edge(i - kBefore), to = edge(i - kBefore + 1);
        for (const auto& x : channels)
            for (std::int64_t n = std::max<std::int64_t>(0, from); n < std::min(to, frames); ++n) {
                const double d = static_cast<double>(x[idx(n)]) - (n > 0 ? x[idx(n - 1)] : 0.0f);
                energy[idx(i)] += d * d;
            }
    }
    Attack attack{time, 0.0};
    double steepest = 0.0;
    for (int i = kWindow; i + kWindow <= kBefore + kAfter; ++i) {
        double before = 0.0, after = 0.0;
        for (int k = 0; k < kWindow; ++k) {
            before += energy[idx(i - 1 - k)];
            after += energy[idx(i + k)];
        }
        const double rise = std::sqrt(after) - std::sqrt(before);
        if (rise > steepest) {
            steepest = rise;
            attack = {std::max(0.0, static_cast<double>(edge(i - kBefore)) / sampleRate), rise / (std::sqrt(after) + std::sqrt(before))};
        }
    }
    return attack;
}

std::vector<double> findOnsets(const std::vector<double>& curve, const Channels& channels, std::int64_t frames, double sampleRate) {
    const auto count = static_cast<int>(curve.size());
    const double strongest = curve.empty() ? 0.0 : *std::max_element(curve.begin(), curve.end());
    std::vector<double> onsets, around;
    double threshold = 0.0;
    int last = -1000;
    for (int t = 0; t < count; ++t) {
        // Noisy and beating sounds make the curve restless all the time; an onset has to rise well above that.
        if (t % 50 == 0) {
            around.assign(curve.begin() + std::max(0, t - 200), curve.begin() + std::min(count, t + 200));
            const auto low = around.begin() + static_cast<std::ptrdiff_t>(around.size() * 3 / 10);
            std::nth_element(around.begin(), low, around.end());
            threshold = std::max(0.03 * strongest, 0.1 + 6.0 * *low);
        }
        const double v = curve[idx(t)];
        if (v < threshold || t - last < 8) continue;
        bool highest = true;
        for (int i = std::max(0, t - 6); i < std::min(count, t + 7); ++i) highest = highest && (curve[idx(i)] < v || (curve[idx(i)] == v && i >= t));
        if (!highest) continue;
        const Attack attack = findAttack(channels, frames, sampleRate, t / kOnsetRate);
        // A note that is cut off also spreads over the spectrum, but nothing gets louder.
        if (v < 0.4 && attack.rise < 0.22) continue;
        last = t;
        if (onsets.empty() || attack.time > onsets.back() + 0.02) onsets.push_back(attack.time);
    }
    return onsets;
}

// How well a pulse of `period` curve steps fits. The curve is compared with itself, shifted by 1 to 4 beats.
class PulseFinder {
public:
    explicit PulseFinder(const std::vector<double>& curve) : x_(curve.size()) {
        const auto n = static_cast<std::int64_t>(curve.size());
        // Only what stands out from its surroundings counts, spread a little so that loose timing still matches.
        std::vector<double> sharp(curve.size());
        double sum = 0.0;
        constexpr std::int64_t kReach = 40;
        for (std::int64_t i = 0; i < std::min(kReach, n); ++i) sum += curve[idx(i)];
        for (std::int64_t i = 0; i < n; ++i) {
            if (i + kReach < n) sum += curve[idx(i + kReach)];
            if (i - kReach - 1 >= 0) sum -= curve[idx(i - kReach - 1)];
            const std::int64_t width = std::min(n - 1, i + kReach) - std::max<std::int64_t>(0, i - kReach) + 1;
            sharp[idx(i)] = std::max(0.0, curve[idx(i)] - sum / static_cast<double>(width));
        }
        double mean = 0.0;
        for (std::int64_t i = 0; i < n; ++i) {
            for (std::int64_t k = -4; k <= 4; ++k)
                if (i + k >= 0 && i + k < n) x_[idx(i)] += sharp[idx(i + k)] * static_cast<double>(5 - std::abs(k)) / 25.0;
            mean += x_[idx(i)] / static_cast<double>(n);
        }
        for (auto& v : x_) v -= mean;
        const std::int64_t lags = std::min<std::int64_t>(n * 3 / 4, 1700);
        r_.resize(idx(std::max<std::int64_t>(lags, 1)), 0.0);
        std::vector<double> before(idx(n) + 1, 0.0);
        for (std::int64_t i = 0; i < n; ++i) before[idx(i) + 1] = before[idx(i)] + x_[idx(i)] * x_[idx(i)];
        for (std::int64_t lag = 0; lag < static_cast<std::int64_t>(r_.size()); ++lag) {
            double product = 0.0;
            for (std::int64_t i = 0; i + lag < n; ++i) product += x_[idx(i)] * x_[idx(i + lag)];
            const double norm = std::sqrt(before[idx(n - lag)] * (before[idx(n)] - before[idx(lag)]));
            r_[idx(lag)] = norm > 0.0 ? product / norm : 0.0;
        }
    }

    // Similarity at a lag, looking one percent to both sides. Beyond the longest lag: none.
    double at(double lag) const noexcept {
        const auto reach = std::max(1.0, 0.01 * lag);
        double best = -1.0;
        for (auto i = static_cast<std::int64_t>(std::ceil(lag - reach)); i <= static_cast<std::int64_t>(lag + reach); ++i)
            if (i >= 0 && i < static_cast<std::int64_t>(r_.size())) best = std::max(best, r_[idx(i)]);
        return best;
    }
    double longest() const noexcept { return static_cast<double>(r_.size()) - 1.0; }

    double strength(double period) const noexcept {
        static constexpr std::array<double, 4> weights{0.4, 0.3, 0.1, 0.2};
        double sum = 0.0, total = 0.0;
        for (int k = 1; k <= 4; ++k) {
            if (period * k > longest()) break;
            sum += weights[idx(k - 1)] * std::max(0.0, at(period * k));
            total += weights[idx(k - 1)];
        }
        return total > 0.0 ? sum / total : 0.0;
    }

    // Measures the period over more and more beats, each time with half the error.
    double refine(double period) const noexcept {
        for (int beats = 1; beats <= 32 && beats * period < longest() - 2.0; beats *= 2) {
            const double lag = beats * period, reach = std::max(2.0, 0.02 * lag / beats + 2.0);
            std::int64_t top = -1;
            for (auto i = static_cast<std::int64_t>(std::ceil(lag - reach)); i <= static_cast<std::int64_t>(lag + reach); ++i)
                if (i > 0 && i + 1 < static_cast<std::int64_t>(r_.size()) && r_[idx(i)] >= r_[idx(i - 1)] && r_[idx(i)] >= r_[idx(i + 1)] && (top < 0 || r_[idx(i)] > r_[idx(top)])) top = i;
            if (top < 0 || r_[idx(top)] < 0.1) continue;
            const double a = r_[idx(top - 1)], b = r_[idx(top)], c = r_[idx(top + 1)], bend = a - 2.0 * b + c;
            period = (static_cast<double>(top) + (bend < 0.0 ? 0.5 * (a - c) / bend : 0.0)) / beats;
        }
        return period;
    }

private:
    std::vector<double> x_, r_;
};

void estimateTempo(const std::vector<double>& curve, AudioReport& report) {
    if (report.onsets.size() < 4) return;
    const PulseFinder pulse(curve);
    const auto beatsAt = [&](double bpm) { return report.seconds * bpm / 60.0; };
    // Any two hits are some period apart, so it takes about a bar to tell a pulse from chance.
    const auto strength = [&](double bpm) { return pulse.strength(60.0 * kOnsetRate / bpm) * std::clamp((beatsAt(bpm) - 1.5) / 2.5, 0.0, 1.0); };
    // Does the file have the length of a loop: 1, 2, 4, 8... bars?
    const auto isLoop = [&](double bpm) {
        const double doublings = std::log2(beatsAt(bpm) / 4.0);
        return doublings > -0.1 && std::abs(doublings - std::round(doublings)) < 0.008;
    };

    double best = 0.0, bpm = 0.0;
    for (double candidate = 30.0; candidate <= 300.0; candidate *= 1.005) {
        const double octavesOff = candidate < 70.0 ? std::log2(70.0 / candidate) : candidate > 180.0 ? std::log2(candidate / 180.0) : 0.0;
        const double tieBreak = std::exp(-0.1 * std::pow(std::log2(candidate / 120.0), 2.0)) * (isLoop(candidate) ? 1.3 : 1.0);
        if (const double s = strength(candidate) * std::exp2(-octavesOff) * tieBreak; s > best) {
            best = s;
            bpm = candidate;
        }
    }
    if (bpm <= 0.0) return;

    // A rhythm that repeats every beat also repeats every second beat, so half and double speed fit nearly as
    // well. People tap along at a medium speed, with about two notes per beat; that settles what is meant.
    const auto likelihood = [&](double candidate) {
        if (candidate < 30.0 || candidate > 300.0) return 0.0;
        const double speed = std::log2(candidate / 138.0), density = std::log2(report.onsetsPerSecond * 60.0 / candidate / 1.96);
        return strength(candidate) / (1.0 + speed * speed) * std::exp(-0.55 * density * density);
    };
    const double found = bpm;
    for (const double factor : {0.25, 0.5, 2.0, 4.0})
        if (likelihood(found * factor) > likelihood(bpm)) bpm = found * factor;
    bpm = 60.0 * kOnsetRate / pulse.refine(60.0 * kOnsetRate / bpm);

    // A file that is a whole number of bars long is a loop, and its length gives the tempo exactly. In one or
    // two bars there is little to measure the tempo with, so those need more tolerance.
    const double beats = 4.0 * std::round(beatsAt(bpm) / 4.0);
    if (beats > 0.0 && std::abs(report.seconds - beats * 60.0 / bpm) < (beats > 8.0 ? 0.01 : 0.025)) bpm = beats * 60.0 / report.seconds;

    report.bpm = std::clamp(bpm, 30.0, 300.0);
    report.bpmConfidence = std::clamp(strength(report.bpm), 0.0, 1.0);
    const double half = likelihood(0.5 * report.bpm), twice = likelihood(2.0 * report.bpm);
    if (std::max(half, twice) > 0.6 * likelihood(report.bpm)) report.bpmAlternative = half > twice ? 0.5 * report.bpm : 2.0 * report.bpm;
}

}  // namespace

// --------------------------------------------------------------------------------------- analyse
AudioReport analyse(const AudioData& audio, const AnalysisOptions& options) {
    AudioReport report;
    report.bandDb.fill(kSilenceDb);
    report.sampleRate = audio.sampleRate;
    report.channels = audio.numChannels();
    const std::int64_t frames = framesOf(audio);
    if (frames == 0) return report;
    report.seconds = static_cast<double>(frames) / audio.sampleRate;
    for (const auto& c : audio.channels) report.invalidSamples += std::count_if(c.begin(), c.begin() + frames, isBroken);
    Channels repaired;
    const Channels& channels = withoutBroken(audio, repaired);

    measureLoudness(channels, frames, options.loudnessInterval, report);
    measureLevels(channels, frames, report);
    findSilence(channels, frames, options, report);
    std::vector<Partial> partials;
    measureTone(channels, frames, report, options.harmony ? &partials : nullptr);
    if (options.harmony) measureHarmony(partials, report);
    if (options.rhythm) {
        const auto curve = onsetCurve(channels, frames, audio.sampleRate);
        report.onsets = findOnsets(curve, channels, frames, audio.sampleRate);
        report.onsetsPerSecond = static_cast<double>(report.onsets.size()) / report.seconds;
        estimateTempo(curve, report);
    }
    return report;
}

// ----------------------------------------------------------------------------------- spectrogram
double Spectrogram::rowHz(int row) const noexcept { return lowHz * std::pow(highHz / lowHz, (row + 0.5) / std::max(1, rows)); }

int Spectrogram::rowAt(double hz) const noexcept {
    if (rows <= 0 || !(hz >= lowHz) || hz >= highHz) return -1;
    return std::clamp(static_cast<int>(std::log(hz / lowHz) / std::log(highHz / lowHz) * rows), 0, rows - 1);
}

Spectrogram spectrogram(const AudioData& audio, const SpectrogramOptions& options) {
    Spectrogram s;
    const std::int64_t frames = framesOf(audio);
    if (frames == 0) return s;
    Channels repaired;
    const Channels& channels = withoutBroken(audio, repaired);
    s.columns = std::clamp(options.columns, 1, kMaxColumns);
    s.rows = std::clamp(options.rows, 1, kMaxRows);
    s.seconds = static_cast<double>(frames) / audio.sampleRate;
    s.highHz = std::clamp(options.highHz, 20.0, 0.5 * audio.sampleRate);
    s.lowHz = std::clamp(options.lowHz, 1.0, 0.5 * s.highHz);
    s.db.assign(idx(s.columns) * idx(s.rows), static_cast<float>(kSilenceDb));

    // Low rows need long frames to tell neighbouring notes apart, high rows short ones to show when things
    // happen. So each row uses the shortest frame whose resolution is as fine as the row.
    const double step = std::pow(s.highHz / s.lowHz, 1.0 / s.rows);
    constexpr double kResolution = 1.5;             // bandwidth of a Hann window in bins
    const int shortest = frameSize(0.02, audio.sampleRate), longest = frameSize(0.34, audio.sampleRate);
    const auto frameFor = [&](int row) {
        const double hz = s.lowHz * std::pow(step, row);
        int size = shortest;
        while (size < longest && kResolution * audio.sampleRate / size > hz * (step - 1.0)) size *= 2;
        return size;
    };
    const double columnFrames = static_cast<double>(frames) / s.columns;
    for (int first = 0, end = 0; first < s.rows; first = end) {
        const int size = frameFor(first);
        end = first + 1;
        while (end < s.rows && frameFor(end) == size) ++end;

        Fft fft(size);
        const double binHz = fft.binHz(audio.sampleRate);
        std::vector<float> frame(idx(size)), magnitude(idx(fft.bins()));
        std::vector<double> power(idx(fft.bins())), below(idx(fft.bins()) + 1, 0.0);
        const int parts = std::max(1, static_cast<int>(std::ceil(columnFrames / (0.5 * size))));
        for (int column = 0; column < s.columns; ++column) {
            std::fill(power.begin(), power.end(), 0.0);
            for (int part = 0; part < parts; ++part) {
                const std::int64_t centre = std::llround(columnFrames * (column + (part + 0.5) / parts));
                for (const auto& x : channels) {
                    copyFrame(x, frames, centre - size / 2, size, frame.data());
                    fft.spectrum(frame.data(), magnitude.data());
                    for (std::size_t k = 0; k < power.size(); ++k) power[k] += static_cast<double>(magnitude[k]) * magnitude[k];
                }
            }
            for (std::size_t k = 0; k < power.size(); ++k) below[k + 1] = below[k] + power[k];
            // Power between two frequencies, given in bins; bin k covers k - 0.5 to k + 0.5.
            const auto upTo = [&](double bin) {
                const double at = std::clamp(bin + 0.5, 0.0, static_cast<double>(power.size()));
                const auto whole = std::min(static_cast<std::size_t>(at), power.size() - 1);
                return below[whole] + (at - static_cast<double>(whole)) * power[whole];
            };
            const double scale = 1.0 / (kResolution * parts * static_cast<double>(channels.size()));
            for (int row = first; row < end; ++row) {
                const double low = s.lowHz * std::pow(step, row) / binHz, high = low * step;
                const double centre = 0.5 * (low + high), half = 0.5 * std::max(high - low, kResolution);
                s.db[idx(column) * idx(s.rows) + idx(row)] = static_cast<float>(powerToDb((upTo(centre + half) - upTo(centre - half)) * scale));
            }
        }
    }
    return s;
}

// -------------------------------------------------------------------------------------- waveform
WaveformHistogram waveformHistogram(const AudioData& audio, int columns, int rows) {
    WaveformHistogram h;
    const std::int64_t frames = framesOf(audio);
    if (frames == 0 || columns < 1 || rows < 1) return h;
    h.columns = columns = std::min(columns, kMaxColumns);
    h.rows = rows = std::min(rows, kMaxRows);
    h.range.resize(idx(columns));
    h.density.assign(idx(columns) * idx(rows), 0.0f);
    std::vector<std::int64_t> visits(idx(rows));
    for (int column = 0; column < columns; ++column) {
        const std::int64_t from = frames * column / columns, to = std::max(from + 1, frames * (column + 1) / columns);
        std::fill(visits.begin(), visits.end(), 0);
        float low = 1.0e9f, high = -1.0e9f;
        double energy = 0.0;
        for (const auto& x : audio.channels)
            for (std::int64_t i = from; i < to; ++i) {
                const float v = isBroken(x[idx(i)]) ? 0.0f : x[idx(i)];
                low = std::min(low, v);
                high = std::max(high, v);
                energy += static_cast<double>(v) * v;
                const float height = (std::clamp(v, -1.0f, 1.0f) + 1.0f) * 0.5f;
                ++visits[idx(std::min(static_cast<int>(height * static_cast<float>(rows)), rows - 1))];
            }
        const double count = static_cast<double>(to - from) * static_cast<double>(audio.channels.size());
        h.range[idx(column)] = {low, high, static_cast<float>(std::sqrt(energy / count))};
        for (int row = 0; row < rows; ++row) h.density[idx(column) * idx(rows) + idx(row)] = static_cast<float>(static_cast<double>(visits[idx(row)]) / count);
    }
    return h;
}

}  // namespace bitlody::dsp
