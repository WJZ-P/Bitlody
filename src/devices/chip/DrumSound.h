#pragma once
// Recipe of a synthesised drum. Every drum is a tone that falls in pitch, filtered noise or cymbal
// metal, and a click, in different proportions. The kits are tables of these recipes.

namespace bitlody::chip {

enum class DrumShape { sine, triangle, square, pulse, saw };        // triangle is the 4-bit one of the chip synth, pulse has 25%
enum class DrumFilter { low, band, high };

struct DrumSound {
    // Tone: one or two oscillators.
    float tone = 0.0f;              // level, 1 = full
    DrumShape shape = DrumShape::sine;
    float hz = 100.0f;              // where the pitch comes to rest
    float bend = 0.0f;              // semitones above that at the start ...
    float bendMs = 30.0f;           // ... and how long the fall takes
    float toneMs = 200.0f;          // time to die away (-60 dB)
    float ratio = 1.5f;             // frequency of the second oscillator relative to the first
    float second = 0.0f;            // its level relative to the first
    float fm = 0.0f;                // it also bends the phase of the first by up to this many cycles (sine only); metallic
    float toneBand = 0.0f;          // Hz of a band-pass for the tone, 0 = none

    // Noise and metal share a filter and an envelope.
    float noise = 0.0f;             // level
    float clock = 0.0f;             // 0 = white noise; otherwise the clock of a chip noise generator in Hz
    bool shortNoise = false;        // the metallic, repeating chip noise
    float metal = 0.0f;             // level of six square waves, the source of analog hats and cymbals
    float metalTune = 1.0f;         // their pitch, 1 = as in the TR-808
    DrumFilter filter = DrumFilter::high;
    float cutoff = 1000.0f, q = 0.7f;
    float noiseMs = 100.0f;         // time to die away (-60 dB)
    float swellMs = 0.0f;           // fade-in, for shakers
    int bursts = 1;                 // more than one: a hand clap
    float gapMs = 10.0f;            // time between the bursts

    // Click: a very short noise.
    float click = 0.0f;             // level
    float clickHz = 4000.0f;        // low-pass
    float clickMs = 3.0f;

    // Treatment
    float drive = 0.0f;             // 0 = clean, 1 = slightly fat, 5 = distorted
    int bits = 16;
    float rate = 0.0f;              // Hz of a lo-fi converter, 0 = off
    float level = 0.0f;             // dB
};

inline constexpr int kDrumKits = 7;     // 8-bit, 808, 909, lo-fi, acoustic, industrial, toy; order of the parameter "kit"

// The sound of a pad (index into drumPads()) in a kit.
const DrumSound& drumSound(int kit, int pad) noexcept;

}  // namespace bitlody::chip
