#pragma once
// Measures audio: loudness, levels, tonal balance, stereo image, silence, rhythm and harmony. This is how
// an AI hears what it made, and how imported loops get their tempo.
//
//     const auto report = dsp::analyse(*audio);
//     if (report.truePeakDb > -1.0) ...
//
//     const auto picture = dsp::spectrogram(*audio, {.columns = 640, .rows = 160});
//
// Offline and deterministic: the same audio always gives the same numbers. For any thread except the audio
// thread; four minutes of stereo take about a second. Levels are dB and never lower than kSilenceDb, which
// stands for "nothing there", so every value can be written to JSON.
#include "core/Model.h"
#include "dsp/AudioData.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace bitlody::dsp {

struct AnalysisOptions {
    double loudnessInterval = 1.0;      // seconds covered by each value of loudnessOverTime (one bar is a good choice), 0 = leave it out
    double silenceDb = -60.0;           // samples below this level count as silence
    double minGapSeconds = 0.5;         // shortest pause listed in `gaps`
    bool rhythm = true;                 // find onsets and the tempo
    bool harmony = true;                // find chroma, tuning and key
};

// The frequency ranges of AudioReport::bandDb. Below 10 Hz nothing is counted, so a DC offset is not "sub".
struct FrequencyBand {
    const char* id;
    const char* name;
    const char* nameZh;
    double lowHz, highHz;
};
inline constexpr std::size_t kNumBands = 7;
inline constexpr std::array<FrequencyBand, kNumBands> kFrequencyBands{{
    {"sub", "Sub", "超低频", 10.0, 60.0},
    {"bass", "Bass", "低频", 60.0, 250.0},
    {"low_mid", "Low mids", "中低频", 250.0, 500.0},
    {"mid", "Mids", "中频", 500.0, 2000.0},
    {"high_mid", "High mids", "中高频", 2000.0, 6000.0},
    {"high", "Highs", "高频", 6000.0, 12000.0},
    {"air", "Air", "极高频", 12000.0, 1.0e9},
}};

struct TimeRange {
    double start = 0.0, end = 0.0;      // seconds
};

struct AudioReport {
    double seconds = 0.0;
    double sampleRate = 0.0;
    int channels = 0;
    std::int64_t invalidSamples = 0;    // not a number, infinite or beyond +120 dB: a broken device. Measured as 0

    // ---- Loudness after ITU-R BS.1770-4 and EBU R 128, in LUFS
    double integratedLufs = kSilenceDb; // the whole file, gated: pauses do not lower it. Shorter than 0.4 s: ungated
    double maxMomentaryLufs = kSilenceDb;   // loudest 0.4 s
    double maxShortTermLufs = kSilenceDb;   // loudest 3 s (the whole file when it is shorter)
    double loudnessRange = 0.0;         // LU between quiet and loud passages; 0 below 3 s, meaningful from about a minute
    std::vector<double> loudnessOverTime;   // ungated LUFS of consecutive intervals; the last one may be shorter

    // ---- Levels, dB relative to full scale
    double samplePeakDb = kSilenceDb;
    double truePeakDb = kSilenceDb;     // dBTP: peak of the continuous signal, 4x oversampled
    double rmsDb = kSilenceDb;          // of all channels together; a full scale sine reads -3
    double crestDb = 0.0;               // sample peak minus RMS: about 3 for a sine, 8 to 20 for music
    std::int64_t clippedSamples = 0;    // beyond full scale, or in a row of 3 or more equal samples at full scale
    double dcOffset = 0.0;              // linear, of the channel where it is largest

    // ---- Stereo
    double correlation = 1.0;           // 1 mono, 0 unrelated or one-sided, -1 out of phase (vanishes in mono)
    double width = 0.0;                 // share of the side signal in the energy: 0 mono, 0.5 unrelated, 1 out of phase
    double balanceDb = 0.0;             // right minus left: positive = louder on the right

    // ---- Tone
    std::array<double, kNumBands> bandDb{};     // energy of kFrequencyBands relative to all of them together, <= 0
    double centroidHz = 0.0;            // centre of the amplitude spectrum: about 500 dull, 2000 balanced, 4000 and up bright
    double slopeDbPerOctave = 0.0;      // tilt of the spectrum, 50 Hz to 10 kHz: white noise 0, pink noise -3, finished mixes -4 to -6

    // ---- Silence, in seconds
    double leadingSilence = 0.0;        // the full length when the file is silent
    double trailingSilence = 0.0;
    std::vector<TimeRange> gaps;        // pauses in between

    // ---- Rhythm
    std::vector<double> onsets;         // seconds where notes or hits begin
    double onsetsPerSecond = 0.0;
    double bpm = 0.0;                   // 30 to 300, 0 = no steady pulse found
    double bpmConfidence = 0.0;         // 0..1, trust it from about 0.5
    double bpmAlternative = 0.0;        // the same pulse counted at half or double speed, when that is nearly as likely; otherwise 0

    // ---- Harmony
    std::array<double, 12> chroma{};    // how much each pitch class C, C#, ... B sounds; the strongest is 1. All 0 = nothing pitched
    double tuningCents = 0.0;           // deviation from A4 = 440 Hz, -50..50
    Key key;                            // scale is "major" or "minor"
    double keyConfidence = 0.0;         // 0..1; relative keys (C major and A minor) are hard to tell apart and score about 0.5
};

AudioReport analyse(const AudioData& audio, const AnalysisOptions& options = {});

// ------------------------------------------------------------------------------------- spectrogram
struct SpectrogramOptions {
    int columns = 512;                  // time
    int rows = 128;                     // frequency, spaced evenly in octaves
    double lowHz = 30.0, highHz = 18000.0;
};

// Level over time and frequency. 0 dB is a full scale sine.
struct Spectrogram {
    int columns = 0, rows = 0;
    double seconds = 0.0;               // length covered by all columns
    double lowHz = 0.0, highHz = 0.0;   // lower edge of row 0, upper edge of the last row
    std::vector<float> db;              // column after column, each from low to high frequency

    float at(int column, int row) const noexcept { return db[static_cast<std::size_t>(column) * static_cast<std::size_t>(rows) + static_cast<std::size_t>(row)]; }
    double rowHz(int row) const noexcept;       // centre frequency
    int rowAt(double hz) const noexcept;        // -1 = outside
};

Spectrogram spectrogram(const AudioData& audio, const SpectrogramOptions& options = {});

// ---------------------------------------------------------------------------------------- waveform
// A waveform picture with depth: for each column of time, how often the signal visits each level.
struct WaveformHistogram {
    struct Column { float low = 0.0f, high = 0.0f, rms = 0.0f; };       // linear
    int columns = 0, rows = 0;
    std::vector<Column> range;
    std::vector<float> density;         // column after column; row 0 is level -1, the last row +1. Each column adds up to 1

    float at(int column, int row) const noexcept { return density[static_cast<std::size_t>(column) * static_cast<std::size_t>(rows) + static_cast<std::size_t>(row)]; }
};

// All channels are counted together. `rows` should be odd, so that silence falls into the middle row.
WaveformHistogram waveformHistogram(const AudioData& audio, int columns, int rows);

}  // namespace bitlody::dsp
