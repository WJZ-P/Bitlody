#include "dsp/Transcription.h"

#include "dsp/Analysis.h"
#include "dsp/Fft.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <utility>

namespace bitlody::dsp {
namespace {

constexpr int kWindow = 1024, kHop = 160;

// A centred low-pass kernel keeps the time origin unchanged. Precompute fractional
// phases so that downsampling long recordings costs no trigonometry per sample.
std::vector<float> resampleMono(const std::vector<float>& input, double rate, const std::atomic<bool>& cancelled) {
    constexpr int phases = 128, half = 24;
    const double cutoff = std::min(1.0, kProbeRate / rate) * 0.92;
    std::array<std::array<float, 2 * half>, phases> kernels{};
    for (int p = 0; p < phases; ++p) {
        double sum = 0;
        for (int j = 1 - half; j <= half; ++j) {
            const double x = j - static_cast<double>(p) / phases;
            const double theta = std::numbers::pi * x;
            const double v = (x == 0.0 ? cutoff : std::sin(theta * cutoff) / theta) * (0.5 + 0.5 * std::cos(theta / half));
            kernels[p][j + half - 1] = static_cast<float>(v);
            sum += v;
        }
        for (auto& v : kernels[p]) v = static_cast<float>(v / sum);
    }
    std::vector<float> out(static_cast<std::size_t>(std::ceil(input.size() * kProbeRate / rate)));
    for (std::size_t i = 0; i < out.size(); ++i) {
        if ((i % 16384) == 0 && cancelled) return {};
        const double at = i * rate / kProbeRate;
        const auto base = static_cast<int>(at);
        const auto& row = kernels[std::clamp(static_cast<int>((at - base) * phases), 0, phases - 1)];
        double value = 0.0;
        const int first = std::max(1 - half, -base), last = std::min(half, static_cast<int>(input.size()) - base - 1);
        for (int j = first; j <= last; ++j) value += input[base + j] * row[j + half - 1];
        out[i] = static_cast<float>(value);
    }
    return out;
}

PitchFrame measure(const std::vector<float>& signal, int start, Fft& fft) {
    PitchFrame f;
    const int last = std::min(start + kHop, static_cast<int>(signal.size()));
    double energy = 0;
    for (int i = start; i < last; ++i) energy += static_cast<double>(signal[i]) * signal[i];
    f.rms = static_cast<float>(std::sqrt(energy / (last - start)));
    if (f.rms < 0.001f) return f;

    std::array<float, kWindow> audio{};
    std::array<float, kWindow / 2 + 1> magnitude{};
    const int first = start + kHop / 2 - kWindow / 2;
    for (int i = std::max(0, -first); i < std::min(kWindow, static_cast<int>(signal.size()) - first); ++i)
        audio[i] = signal[first + i];
    fft.spectrum(audio.data(), magnitude.data());
    std::array<int, 3> best{};
    double power = 0;
    for (int bin = 1; bin <= 270; ++bin) {
        power += magnitude[bin] * magnitude[bin];
        if (bin < 3 || magnitude[bin] <= magnitude[bin - 1] || magnitude[bin] < magnitude[bin + 1]) continue;
        int candidate = bin;
        for (int& found : best)
            if (found == 0 || (candidate && magnitude[candidate] > magnitude[found])) std::swap(candidate, found);
    }
    if (!best[0] || power < 1e-10) return f;
    for (int i = 0; i < 3 && best[i]; ++i) {
        const int b = best[i];
        const auto level = [&](int n) { return std::log(std::max(1.0e-10f, magnitude[n])); };
        const float left = level(b - 1), centre = level(b), right = level(b + 1);
        const float curvature = left + right - 2 * centre;
        const float delta = curvature < -1.0e-6f ? 0.5f * (left - right) / curvature : 0.0f;
        f.peaksHz[i] = (b + std::clamp(delta, -0.5f, 0.5f)) * kProbeRate / kWindow;
    }
    f.prominence = static_cast<float>(magnitude[best[0]] / std::sqrt(power));
    if (f.prominence >= 0.32f) {
        f.pitchHz = f.peaksHz[0];
        // A strong first harmonic can be louder than the fundamental.
        for (int i = 1; i < 3 && best[i]; ++i)
            if (magnitude[best[i]] > magnitude[best[0]] * 0.45f && std::abs(f.peaksHz[0] / f.peaksHz[i] - 2.0f) < 0.035f)
                f.pitchHz = f.peaksHz[i];
    }
    return f;
}

}  // namespace

Result<PitchEvidence> inspectPitches(const AudioData& input, const std::string& channel, const std::atomic<bool>& cancelled) {
    if (!(input.sampleRate >= 8000 && input.sampleRate <= 384000) || input.frames() <= 0 || input.seconds() > kProbeMaxSeconds + 0.001)
        return makeError("out_of_range", "Choose a nonempty range of up to 300 seconds at 8 to 384 kHz.");
    if (channel != "mid" && channel != "side" && channel != "left" && channel != "right")
        return makeError("invalid_params", "Choose left, right, mid or side.");
    const auto* l = input.channel(0);
    const auto* r = input.channel(1);
    std::vector<float> mono(static_cast<std::size_t>(input.frames()));
    const float lw = channel == "left" ? 1 : channel == "right" ? 0 : 0.5f;
    const float rw = channel == "side" ? -0.5f : 1.0f - lw;
    for (std::size_t i = 0; i < mono.size(); ++i) {
        mono[i] = l[i] * lw + r[i] * rw;
        if (!std::isfinite(mono[i]) || std::abs(mono[i]) > 1e6f) return makeError("invalid_audio", "Audio contains non-finite or invalid samples.");
    }
    PitchEvidence evidence;
    evidence.samples = input.sampleRate == kProbeRate ? std::move(mono) : resampleMono(mono, input.sampleRate, cancelled);
    Fft fft(kWindow);
    for (int i = 0; i < static_cast<int>(evidence.samples.size()); i += kHop) {
        if (cancelled) break;
        evidence.frames.push_back(measure(evidence.samples, i, fft));
    }
    if (cancelled) return makeError("cancelled", "Stopped pitch analysis.");
    AudioData sound;
    sound.sampleRate = kProbeRate;
    sound.channels.push_back(std::move(evidence.samples));
    AnalysisOptions settings;
    settings.harmony = false;
    const auto report = analyse(sound, settings);
    evidence.samples = std::move(sound.channels.front());
    evidence.bpm = report.bpm;
    evidence.alternateBpm = report.bpmAlternative;
    evidence.bpmConfidence = report.bpmConfidence;
    evidence.onsets = report.onsets;
    return evidence;
}

std::vector<PitchEvent> melodyCandidates(const PitchEvidence& evidence) {
    std::vector<PitchEvent> notes;
    const auto& frames = evidence.frames;
    const double duration = static_cast<double>(evidence.samples.size()) / kProbeRate;
    const auto pitchAt = [&](int i) {
        const float hz = frames[i].pitchHz;
        return hz > 0 ? static_cast<int>(std::lround(69.0 + 12.0 * std::log2(hz / 440.0))) : -1;
    };
    const int count = static_cast<int>(frames.size());
    for (int start = 0; start < count;) {
        const int pitch = pitchAt(start);
        if (pitch < 0 || pitch > 127) { ++start; continue; }
        int end = start;
        double peak = 0.0, score = 0.0;
        while (end < count) {
            // Ignore a one-frame pitch glitch. A fresh attack after a dip can repeat a pitch.
            if (pitchAt(end) != pitch && (end + 1 == count || pitchAt(end + 1) != pitch)) break;
            if (end - start >= 5 && frames[end].rms > 2.0f * frames[end - 1].rms && frames[end].rms > 0.25 * peak) break;
            peak = std::max(peak, static_cast<double>(frames[end].rms));
            score += frames[end].prominence;
            ++end;
        }
        if (end - start >= 4) {
            const int velocity = std::clamp(static_cast<int>(std::lround(120.0 * std::sqrt(peak))), 1, 127);
            notes.push_back({start * kProbeHop, std::min(duration, end * kProbeHop), pitch, velocity, score / (end - start), static_cast<int>(notes.size() + 1)});
        }
        start = end;
    }
    return notes;
}

}  // namespace bitlody::dsp
