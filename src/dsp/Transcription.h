#pragma once
// Non-realtime evidence for a local audio selection. Times are seconds from the first
// rendered sample. Pitch candidates and velocities are estimates, not MIDI probabilities.
#include "core/Result.h"
#include "dsp/AudioData.h"

#include <array>
#include <atomic>
#include <string>
#include <vector>

namespace bitlody::dsp {

inline constexpr int kProbeRate = 16000;
inline constexpr double kProbeHop = 0.01;
inline constexpr double kProbeMaxSeconds = 300.0;

struct PitchFrame {
    float rms = 0;
    float pitchHz = 0;                  // 0 if the frame is unvoiced
    float prominence = 0;
    std::array<float, 3> peaksHz{};
};

struct PitchEvent {
    double start = 0, end = 0;
    int pitch = 0, velocity = 0;
    double score = 0;
    int id = 0;
    bool revised = false;
};

struct PitchEvidence {
    std::vector<float> samples;         // selected channel, anti-aliased, 16 kHz
    std::vector<PitchFrame> frames;
    std::vector<double> onsets;
    double bpm = 0, alternateBpm = 0, bpmConfidence = 0;
};

// Reads one channel (left, right, mid or side) and estimates one foreground pitch per 10 ms.
Result<PitchEvidence> inspectPitches(const AudioData& input, const std::string& channel, const std::atomic<bool>& cancelled);
std::vector<PitchEvent> melodyCandidates(const PitchEvidence& evidence);

}  // namespace bitlody::dsp
