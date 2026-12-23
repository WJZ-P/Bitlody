#include "devices/chip/DrumSound.h"

#include "devices/chip/ChipInstruments.h"
#include "devices/chip/Presets.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <vector>

namespace bitlody::chip {

namespace {

using Kit = std::array<DrumSound, kDrumPads>;
using S = DrumShape;
using F = DrumFilter;

// Order of the pads: kick, snare, clap, rim, closed hat, open hat, crash, ride, low tom, mid tom,
// high tom, cowbell, shaker, claves, perc 1, perc 2. The levels balance the pads of a kit; the volumes of
// the presets below balance the kits.

constexpr Kit kEightBit = {{
    {.tone = 1.0f, .shape = S::triangle, .hz = 49, .bend = 27, .bendMs = 75, .toneMs = 230, .noise = 0.35f, .clock = 9000, .filter = F::low, .cutoff = 9000, .noiseMs = 40, .drive = 0.8f, .bits = 7, .level = -5.5f},
    {.tone = 0.6f, .shape = S::triangle, .hz = 155, .bend = 14, .bendMs = 40, .toneMs = 90, .noise = 0.8f, .clock = 19000, .filter = F::high, .cutoff = 350, .noiseMs = 200, .drive = 1.4f, .bits = 7, .level = -10.5f},
    {.noise = 1.0f, .clock = 15000, .filter = F::band, .cutoff = 1600, .q = 0.8f, .noiseMs = 150, .bursts = 3, .gapMs = 12, .bits = 7, .level = -4},
    {.tone = 0.8f, .shape = S::square, .hz = 880, .bend = 9, .bendMs = 10, .toneMs = 35, .noise = 0.4f, .clock = 40000, .filter = F::high, .cutoff = 2000, .noiseMs = 15, .bits = 7, .level = -5.5f},
    {.noise = 1.0f, .clock = 110000, .filter = F::high, .cutoff = 6000, .noiseMs = 55, .bits = 8, .level = -7},
    {.noise = 1.0f, .clock = 110000, .filter = F::high, .cutoff = 5500, .noiseMs = 330, .bits = 8, .level = -12.5f},
    {.noise = 1.0f, .clock = 52000, .filter = F::high, .cutoff = 1800, .noiseMs = 1300, .bits = 8, .level = -15},
    {.noise = 1.0f, .clock = 130000, .shortNoise = true, .filter = F::high, .cutoff = 4200, .noiseMs = 520, .bits = 8, .level = -19},
    {.tone = 1.0f, .shape = S::triangle, .hz = 82, .bend = 15, .bendMs = 130, .toneMs = 330, .noise = 0.15f, .clock = 12000, .filter = F::low, .cutoff = 8000, .noiseMs = 30, .bits = 7, .level = -6},
    {.tone = 1.0f, .shape = S::triangle, .hz = 110, .bend = 15, .bendMs = 120, .toneMs = 300, .noise = 0.15f, .clock = 12000, .filter = F::low, .cutoff = 8000, .noiseMs = 30, .bits = 7, .level = -5},
    {.tone = 1.0f, .shape = S::triangle, .hz = 147, .bend = 15, .bendMs = 110, .toneMs = 270, .noise = 0.15f, .clock = 12000, .filter = F::low, .cutoff = 8000, .noiseMs = 30, .bits = 7, .level = -6},
    {.tone = 0.6f, .shape = S::square, .hz = 587, .toneMs = 220, .ratio = 1.5f, .second = 0.8f, .bits = 7, .level = -11},
    {.noise = 1.0f, .clock = 180000, .filter = F::high, .cutoff = 7000, .noiseMs = 70, .swellMs = 10, .bits = 8, .level = -2.5f},
    {.tone = 0.8f, .shape = S::square, .hz = 1760, .toneMs = 50, .bits = 7, .level = -7.5f},
    {.tone = 0.7f, .shape = S::pulse, .hz = 170, .bend = 44, .bendMs = 170, .toneMs = 240, .bits = 7, .level = -8.5f},
    {.tone = 0.7f, .shape = S::square, .hz = 1319, .bend = -5, .bendMs = 70, .toneMs = 300, .bits = 7, .level = -10},
}};

constexpr Kit k808 = {{
    {.tone = 1.0f, .hz = 50, .bend = 13, .bendMs = 24, .toneMs = 1000, .click = 0.35f, .clickHz = 2600, .clickMs = 5, .drive = 0.35f, .level = -5.5f},
    {.tone = 0.8f, .hz = 178, .bend = 3, .bendMs = 20, .toneMs = 160, .ratio = 1.85f, .second = 0.5f, .noise = 0.75f, .filter = F::high, .cutoff = 1500, .noiseMs = 230, .click = 0.2f, .clickHz = 7000, .drive = 1.0f, .level = -8.5f},
    {.noise = 1.0f, .filter = F::band, .cutoff = 1150, .q = 1.5f, .noiseMs = 330, .bursts = 4, .gapMs = 10, .level = -2},
    {.tone = 0.8f, .hz = 1667, .toneMs = 30, .ratio = 0.273f, .second = 0.8f, .click = 0.4f, .clickHz = 6000, .clickMs = 4, .drive = 1.5f, .level = -7},
    {.metal = 1.0f, .filter = F::high, .cutoff = 7600, .q = 1.1f, .noiseMs = 85, .level = 10.5f},
    {.metal = 1.0f, .filter = F::high, .cutoff = 7400, .q = 1.1f, .noiseMs = 560, .level = 5.5f},
    {.noise = 0.25f, .metal = 1.0f, .filter = F::high, .cutoff = 3900, .q = 0.8f, .noiseMs = 2000, .level = -2},
    {.tone = 0.05f, .hz = 3180, .toneMs = 500, .ratio = 1.47f, .second = 0.6f, .metal = 1.0f, .metalTune = 1.2f, .filter = F::high, .cutoff = 6200, .q = 0.9f, .noiseMs = 1500},
    {.tone = 1.0f, .hz = 85, .bend = 6, .bendMs = 70, .toneMs = 480, .noise = 0.2f, .filter = F::low, .cutoff = 1100, .noiseMs = 130, .click = 0.15f, .level = -6.5f},
    {.tone = 1.0f, .hz = 124, .bend = 6, .bendMs = 60, .toneMs = 420, .noise = 0.2f, .filter = F::low, .cutoff = 1300, .noiseMs = 120, .click = 0.15f, .level = -7},
    {.tone = 1.0f, .hz = 171, .bend = 6, .bendMs = 50, .toneMs = 360, .noise = 0.2f, .filter = F::low, .cutoff = 1500, .noiseMs = 110, .click = 0.15f, .level = -7},
    {.tone = 1.0f, .shape = S::square, .hz = 540, .toneMs = 400, .ratio = 1.4815f, .second = 0.9f, .toneBand = 2640, .click = 0.3f, .clickHz = 5000, .clickMs = 8, .level = -15},
    {.noise = 1.0f, .filter = F::high, .cutoff = 6800, .noiseMs = 60, .swellMs = 6, .level = -5.5f},
    {.tone = 1.0f, .hz = 2490, .toneMs = 70, .click = 0.2f, .clickHz = 8000, .clickMs = 2, .level = -9},
    {.tone = 1.0f, .hz = 245, .bend = 2, .bendMs = 20, .toneMs = 240, .click = 0.25f, .clickHz = 3000, .level = -7.5f},
    {.tone = 1.0f, .hz = 172, .bend = 2, .bendMs = 25, .toneMs = 280, .click = 0.25f, .clickHz = 2500, .level = -8},
}};

constexpr Kit k909 = {{
    {.tone = 1.0f, .hz = 51, .bend = 28, .bendMs = 48, .toneMs = 470, .click = 0.8f, .clickHz = 6000, .clickMs = 6, .drive = 1.3f, .level = -8},
    {.tone = 0.8f, .hz = 186, .bend = 10, .bendMs = 16, .toneMs = 140, .ratio = 1.53f, .second = 0.6f, .noise = 0.9f, .filter = F::high, .cutoff = 950, .noiseMs = 240, .click = 0.5f, .clickHz = 9000, .drive = 0.6f, .level = -9},
    {.noise = 1.2f, .filter = F::band, .cutoff = 1300, .q = 1.1f, .noiseMs = 260, .bursts = 4, .gapMs = 9, .level = -3},
    {.tone = 0.9f, .hz = 505, .toneMs = 40, .ratio = 1.93f, .second = 0.9f, .click = 0.8f, .clickHz = 7000, .clickMs = 3, .drive = 2.0f, .level = -8},
    {.noise = 0.55f, .metal = 0.7f, .metalTune = 1.4f, .filter = F::high, .cutoff = 6900, .q = 0.9f, .noiseMs = 80, .level = -4.5f},
    {.noise = 0.55f, .metal = 0.7f, .metalTune = 1.4f, .filter = F::high, .cutoff = 6500, .q = 0.9f, .noiseMs = 460, .level = -9},
    {.noise = 0.7f, .metal = 0.5f, .metalTune = 1.6f, .filter = F::high, .cutoff = 4300, .q = 0.7f, .noiseMs = 2300, .click = 0.3f, .clickHz = 12000, .clickMs = 60, .level = -10},
    {.tone = 0.06f, .hz = 3140, .toneMs = 700, .ratio = 1.41f, .second = 0.7f, .fm = 0.2f, .noise = 0.2f, .metal = 0.8f, .metalTune = 2.1f, .filter = F::high, .cutoff = 6500, .q = 0.8f, .noiseMs = 1700, .level = -5},
    {.tone = 1.0f, .hz = 89, .bend = 13, .bendMs = 50, .toneMs = 480, .noise = 0.25f, .filter = F::low, .cutoff = 2200, .noiseMs = 90, .click = 0.35f, .clickHz = 5000, .drive = 0.5f, .level = -9},
    {.tone = 1.0f, .hz = 131, .bend = 13, .bendMs = 45, .toneMs = 420, .noise = 0.25f, .filter = F::low, .cutoff = 2500, .noiseMs = 80, .click = 0.35f, .clickHz = 5000, .drive = 0.5f, .level = -9},
    {.tone = 1.0f, .hz = 178, .bend = 13, .bendMs = 40, .toneMs = 360, .noise = 0.25f, .filter = F::low, .cutoff = 2800, .noiseMs = 70, .click = 0.35f, .clickHz = 5000, .drive = 0.5f, .level = -9},
    {.tone = 1.0f, .shape = S::square, .hz = 587, .toneMs = 280, .ratio = 1.4815f, .second = 0.9f, .toneBand = 2900, .click = 0.4f, .clickHz = 7000, .clickMs = 6, .level = -14},
    {.noise = 1.0f, .filter = F::high, .cutoff = 7600, .noiseMs = 80, .swellMs = 14, .level = -3.5f},
    {.tone = 1.0f, .hz = 2250, .toneMs = 55, .ratio = 1.51f, .second = 0.2f, .click = 0.4f, .clickHz = 9000, .clickMs = 2, .level = -8},
    {.tone = 1.0f, .hz = 330, .bend = 4, .bendMs = 15, .toneMs = 170, .click = 0.5f, .clickHz = 4500, .drive = 0.4f, .level = -8.5f},
    {.tone = 1.0f, .hz = 220, .bend = 4, .bendMs = 18, .toneMs = 220, .click = 0.5f, .clickHz = 3800, .drive = 0.4f, .level = -9.5f},
}};

constexpr Kit kLofi = {{
    {.tone = 1.0f, .hz = 57, .bend = 11, .bendMs = 30, .toneMs = 380, .noise = 0.3f, .filter = F::low, .cutoff = 900, .noiseMs = 110, .click = 0.7f, .clickHz = 2000, .clickMs = 7, .drive = 1.4f, .bits = 8, .rate = 14000, .level = -7},
    {.tone = 0.55f, .hz = 196, .bend = 5, .bendMs = 15, .toneMs = 110, .ratio = 1.62f, .second = 0.5f, .noise = 2.2f, .filter = F::band, .cutoff = 2700, .q = 0.45f, .noiseMs = 240, .click = 0.4f, .clickHz = 5000, .drive = 1.0f, .bits = 8, .rate = 16000, .level = -7.5f},
    {.noise = 1.3f, .filter = F::band, .cutoff = 1050, .q = 0.9f, .noiseMs = 230, .bursts = 3, .gapMs = 12, .drive = 0.6f, .bits = 8, .rate = 14000, .level = -4},
    {.tone = 0.8f, .hz = 610, .toneMs = 55, .ratio = 2.1f, .second = 0.5f, .click = 0.8f, .clickHz = 3500, .clickMs = 5, .drive = 1.0f, .bits = 8, .rate = 14000, .level = -6.5f},
    {.noise = 0.6f, .metal = 0.7f, .metalTune = 1.7f, .filter = F::high, .cutoff = 5200, .q = 0.7f, .noiseMs = 70, .bits = 8, .rate = 18000, .level = -2},
    {.noise = 0.6f, .metal = 0.7f, .metalTune = 1.7f, .filter = F::high, .cutoff = 4800, .q = 0.7f, .noiseMs = 330, .bits = 8, .rate = 18000, .level = -6.5f},
    {.noise = 0.9f, .metal = 0.5f, .metalTune = 2.2f, .filter = F::high, .cutoff = 2600, .q = 0.6f, .noiseMs = 1500, .bits = 9, .rate = 16000, .level = -11},
    {.tone = 0.12f, .hz = 2350, .toneMs = 450, .ratio = 1.53f, .second = 0.7f, .noise = 0.3f, .metal = 0.7f, .metalTune = 2.6f, .filter = F::high, .cutoff = 4800, .q = 0.7f, .noiseMs = 1000, .bits = 9, .rate = 16000, .level = -7.5f},
    {.tone = 1.0f, .hz = 80, .bend = 5, .bendMs = 60, .toneMs = 420, .ratio = 1.56f, .second = 0.25f, .noise = 0.25f, .filter = F::low, .cutoff = 1200, .noiseMs = 110, .click = 0.35f, .clickHz = 2500, .drive = 0.9f, .bits = 8, .rate = 14000, .level = -9},
    {.tone = 1.0f, .hz = 112, .bend = 5, .bendMs = 55, .toneMs = 370, .ratio = 1.56f, .second = 0.25f, .noise = 0.25f, .filter = F::low, .cutoff = 1400, .noiseMs = 100, .click = 0.35f, .clickHz = 2500, .drive = 0.9f, .bits = 8, .rate = 14000, .level = -9.5f},
    {.tone = 1.0f, .hz = 151, .bend = 5, .bendMs = 50, .toneMs = 320, .ratio = 1.56f, .second = 0.25f, .noise = 0.25f, .filter = F::low, .cutoff = 1600, .noiseMs = 90, .click = 0.35f, .clickHz = 2500, .drive = 0.9f, .bits = 8, .rate = 14000, .level = -9.5f},
    {.tone = 1.0f, .shape = S::square, .hz = 523, .toneMs = 260, .ratio = 1.5f, .second = 0.8f, .toneBand = 2100, .click = 0.3f, .clickHz = 4000, .bits = 8, .rate = 14000, .level = -13.5f},
    {.noise = 1.0f, .filter = F::band, .cutoff = 5600, .q = 0.7f, .noiseMs = 90, .swellMs = 18, .bits = 8, .rate = 18000, .level = 0.5f},
    {.tone = 1.0f, .hz = 1850, .toneMs = 65, .click = 0.4f, .clickHz = 5000, .clickMs = 3, .bits = 8, .rate = 14000, .level = -8},
    {.tone = 1.0f, .hz = 350, .bend = 2, .bendMs = 15, .toneMs = 160, .ratio = 1.8f, .second = 0.3f, .click = 0.5f, .clickHz = 3000, .drive = 0.6f, .bits = 8, .rate = 14000, .level = -9},
    {.tone = 1.0f, .hz = 245, .bend = 2, .bendMs = 18, .toneMs = 200, .ratio = 1.8f, .second = 0.3f, .click = 0.5f, .clickHz = 2600, .drive = 0.6f, .bits = 8, .rate = 14000, .level = -9.5f},
}};

constexpr Kit kAcoustic = {{
    {.tone = 1.0f, .hz = 62, .bend = 7, .bendMs = 22, .toneMs = 330, .ratio = 1.72f, .second = 0.3f, .noise = 0.4f, .filter = F::low, .cutoff = 480, .noiseMs = 120, .click = 0.9f, .clickHz = 3400, .clickMs = 7, .drive = 0.3f, .level = -5},
    {.tone = 0.6f, .hz = 190, .bend = 2, .bendMs = 12, .toneMs = 150, .ratio = 1.77f, .second = 0.6f, .noise = 2.2f, .filter = F::band, .cutoff = 3900, .q = 0.4f, .noiseMs = 300, .click = 0.6f, .clickHz = 9000, .clickMs = 4, .level = -8},
    {.noise = 1.4f, .filter = F::band, .cutoff = 1550, .q = 0.8f, .noiseMs = 190, .bursts = 5, .gapMs = 7, .level = -2},
    {.tone = 0.7f, .hz = 830, .toneMs = 60, .ratio = 2.31f, .second = 0.6f, .click = 1.0f, .clickHz = 6500, .clickMs = 4, .level = -9.5f},
    {.noise = 0.7f, .metal = 0.6f, .metalTune = 2.4f, .filter = F::high, .cutoff = 5600, .q = 0.7f, .noiseMs = 100, .level = -7},
    {.noise = 0.7f, .metal = 0.6f, .metalTune = 2.4f, .filter = F::high, .cutoff = 4800, .q = 0.7f, .noiseMs = 680, .level = -12},
    {.noise = 0.8f, .metal = 0.5f, .metalTune = 2.8f, .filter = F::high, .cutoff = 3000, .q = 0.6f, .noiseMs = 2800, .click = 0.7f, .clickHz = 14000, .clickMs = 90, .level = -12},
    {.tone = 0.12f, .hz = 2780, .toneMs = 1100, .ratio = 1.47f, .second = 0.7f, .fm = 0.25f, .noise = 0.22f, .metal = 0.55f, .metalTune = 3.1f, .filter = F::high, .cutoff = 5800, .q = 0.7f, .noiseMs = 2300, .click = 0.35f, .clickHz = 9000, .clickMs = 5, .level = -7.5f},
    {.tone = 1.0f, .hz = 82, .bend = 3, .bendMs = 45, .toneMs = 680, .ratio = 1.55f, .second = 0.3f, .noise = 0.2f, .filter = F::low, .cutoff = 900, .noiseMs = 140, .click = 0.5f, .clickHz = 2800, .clickMs = 5, .level = -7.5f},
    {.tone = 1.0f, .hz = 116, .bend = 3, .bendMs = 40, .toneMs = 580, .ratio = 1.55f, .second = 0.3f, .noise = 0.2f, .filter = F::low, .cutoff = 1100, .noiseMs = 130, .click = 0.5f, .clickHz = 3000, .clickMs = 5, .level = -8},
    {.tone = 1.0f, .hz = 157, .bend = 3, .bendMs = 35, .toneMs = 490, .ratio = 1.55f, .second = 0.3f, .noise = 0.2f, .filter = F::low, .cutoff = 1300, .noiseMs = 120, .click = 0.5f, .clickHz = 3200, .clickMs = 5, .level = -8},
    {.tone = 1.0f, .shape = S::saw, .hz = 562, .toneMs = 300, .ratio = 1.505f, .second = 0.8f, .toneBand = 1900, .click = 0.6f, .clickHz = 7000, .clickMs = 4, .level = -12.5f},
    {.noise = 1.0f, .filter = F::high, .cutoff = 5600, .q = 0.8f, .noiseMs = 100, .swellMs = 24, .level = -4},
    {.tone = 1.0f, .hz = 2620, .toneMs = 75, .ratio = 1.36f, .second = 0.12f, .click = 0.3f, .clickHz = 9000, .clickMs = 2, .level = -9.5f},
    {.tone = 1.0f, .hz = 392, .bend = 2, .bendMs = 10, .toneMs = 150, .ratio = 1.83f, .second = 0.35f, .click = 0.6f, .clickHz = 4000, .clickMs = 4, .level = -6.5f},
    {.tone = 1.0f, .hz = 288, .bend = 2, .bendMs = 12, .toneMs = 200, .ratio = 1.83f, .second = 0.35f, .click = 0.6f, .clickHz = 3500, .clickMs = 4, .level = -7.5f},
}};

constexpr Kit kIndustrial = {{
    {.tone = 1.0f, .hz = 47, .bend = 31, .bendMs = 60, .toneMs = 480, .ratio = 2.41f, .fm = 0.22f, .noise = 0.5f, .filter = F::band, .cutoff = 1000, .q = 0.6f, .noiseMs = 80, .click = 1.0f, .clickHz = 8000, .clickMs = 8, .drive = 4.0f, .bits = 8, .level = -10.5f},
    {.tone = 0.7f, .hz = 168, .bend = 12, .bendMs = 25, .toneMs = 130, .ratio = 1.41f, .fm = 0.4f, .noise = 1.9f, .filter = F::band, .cutoff = 3000, .q = 0.5f, .noiseMs = 320, .click = 0.7f, .clickHz = 9000, .drive = 3.0f, .bits = 7, .rate = 24000, .level = -11.5f},
    {.noise = 1.5f, .clock = 34000, .filter = F::band, .cutoff = 1700, .q = 0.8f, .noiseMs = 340, .bursts = 5, .gapMs = 15, .drive = 2.0f, .bits = 7, .level = -13.5f},
    {.tone = 0.9f, .hz = 1240, .toneMs = 70, .ratio = 1.73f, .second = 0.4f, .fm = 0.4f, .click = 1.0f, .clickHz = 9000, .drive = 2.0f, .bits = 7, .level = -12},
    {.noise = 0.6f, .clock = 210000, .shortNoise = true, .metal = 0.8f, .metalTune = 1.9f, .filter = F::high, .cutoff = 6200, .q = 1.2f, .noiseMs = 70, .drive = 1.0f, .bits = 7, .level = -11.5f},
    {.noise = 0.6f, .clock = 210000, .shortNoise = true, .metal = 0.8f, .metalTune = 1.9f, .filter = F::high, .cutoff = 5600, .q = 1.2f, .noiseMs = 420, .drive = 1.0f, .bits = 7, .level = -16.5f},
    {.noise = 0.8f, .metal = 1.0f, .metalTune = 0.8f, .filter = F::high, .cutoff = 1700, .q = 0.7f, .noiseMs = 2100, .click = 0.5f, .clickHz = 12000, .clickMs = 60, .drive = 2.0f, .bits = 8, .level = -16.5f},
    {.tone = 0.7f, .hz = 940, .toneMs = 1000, .ratio = 2.76f, .second = 0.4f, .fm = 0.35f, .metal = 0.4f, .metalTune = 2.6f, .filter = F::high, .cutoff = 5000, .noiseMs = 700, .click = 0.6f, .clickHz = 9000, .bits = 8, .level = -17},
    {.tone = 1.0f, .hz = 71, .bend = 14, .bendMs = 70, .toneMs = 520, .ratio = 1.52f, .second = 0.2f, .fm = 0.25f, .click = 0.7f, .clickHz = 5000, .drive = 2.5f, .bits = 8, .level = -11},
    {.tone = 1.0f, .hz = 103, .bend = 14, .bendMs = 60, .toneMs = 450, .ratio = 1.52f, .second = 0.2f, .fm = 0.25f, .click = 0.7f, .clickHz = 5000, .drive = 2.5f, .bits = 8, .level = -11.5f},
    {.tone = 1.0f, .hz = 148, .bend = 14, .bendMs = 50, .toneMs = 380, .ratio = 1.52f, .second = 0.2f, .fm = 0.25f, .click = 0.7f, .clickHz = 5000, .drive = 2.5f, .bits = 8, .level = -12},
    {.tone = 0.9f, .hz = 415, .toneMs = 460, .ratio = 3.31f, .second = 0.3f, .fm = 0.35f, .click = 0.7f, .clickHz = 8000, .drive = 1.0f, .bits = 8, .level = -16},
    {.noise = 1.0f, .filter = F::high, .cutoff = 3900, .q = 1.0f, .noiseMs = 170, .swellMs = 45, .drive = 1.0f, .bits = 7, .level = -13},
    {.tone = 1.0f, .hz = 3080, .toneMs = 130, .ratio = 1.72f, .second = 0.3f, .fm = 0.25f, .click = 0.5f, .clickHz = 10000, .bits = 8, .level = -12.5f},
    {.tone = 0.9f, .hz = 311, .toneMs = 850, .ratio = 1.414f, .second = 0.4f, .fm = 0.55f, .click = 0.8f, .clickHz = 8000, .drive = 1.0f, .bits = 8, .level = -13.5f},
    {.noise = 1.2f, .clock = 13000, .shortNoise = true, .filter = F::band, .cutoff = 1300, .q = 0.6f, .noiseMs = 380, .click = 0.5f, .clickHz = 6000, .drive = 2.0f, .bits = 7, .level = -14},
}};

constexpr Kit kToy = {{
    {.tone = 1.0f, .hz = 104, .bend = 15, .bendMs = 40, .toneMs = 150, .click = 0.4f, .clickHz = 3000, .clickMs = 4, .drive = 0.6f, .bits = 9, .rate = 16000, .level = -4.5f},
    {.tone = 0.6f, .hz = 330, .bend = 3, .bendMs = 10, .toneMs = 80, .noise = 1.2f, .filter = F::band, .cutoff = 3600, .q = 0.8f, .noiseMs = 130, .click = 0.4f, .clickHz = 7000, .drive = 1.6f, .bits = 9, .rate = 16000, .level = -6},
    {.noise = 1.5f, .filter = F::band, .cutoff = 2000, .q = 1.1f, .noiseMs = 90, .bursts = 2, .gapMs = 14, .bits = 9, .rate = 16000, .level = -3.5f},
    {.tone = 1.0f, .hz = 1900, .toneMs = 28, .click = 0.5f, .clickHz = 6000, .bits = 9, .rate = 16000, .level = -7},
    {.noise = 1.0f, .filter = F::high, .cutoff = 6500, .noiseMs = 40, .bits = 9, .rate = 20000, .level = -4},
    {.noise = 1.0f, .filter = F::high, .cutoff = 6000, .noiseMs = 190, .bits = 9, .rate = 20000, .level = -7.5f},
    {.noise = 0.5f, .metal = 0.8f, .metalTune = 3.0f, .filter = F::high, .cutoff = 4300, .noiseMs = 650, .bits = 9, .rate = 20000, .level = -3},
    {.tone = 0.8f, .hz = 2093, .toneMs = 700, .ratio = 2.76f, .second = 0.35f, .click = 0.3f, .clickHz = 8000, .bits = 10, .rate = 20000, .level = -17.5f},
    {.tone = 1.0f, .hz = 196, .bend = 4, .bendMs = 25, .toneMs = 220, .ratio = 2.0f, .second = 0.2f, .click = 0.4f, .clickHz = 4000, .bits = 9, .rate = 16000, .level = -5.5f},
    {.tone = 1.0f, .hz = 262, .bend = 4, .bendMs = 22, .toneMs = 200, .ratio = 2.0f, .second = 0.2f, .click = 0.4f, .clickHz = 4000, .bits = 9, .rate = 16000, .level = -5},
    {.tone = 1.0f, .hz = 330, .bend = 4, .bendMs = 20, .toneMs = 180, .ratio = 2.0f, .second = 0.2f, .click = 0.4f, .clickHz = 4000, .bits = 9, .rate = 16000, .level = -5.5f},
    {.tone = 0.8f, .hz = 988, .toneMs = 190, .ratio = 1.5f, .second = 0.6f, .click = 0.3f, .clickHz = 6000, .bits = 9, .rate = 16000, .level = -9.5f},
    {.noise = 1.0f, .filter = F::high, .cutoff = 7000, .noiseMs = 45, .swellMs = 8, .bursts = 2, .gapMs = 62, .bits = 9, .rate = 20000, .level = -5},
    {.tone = 1.0f, .hz = 1175, .bend = 2, .bendMs = 8, .toneMs = 60, .ratio = 2.6f, .second = 0.2f, .click = 0.3f, .clickHz = 6000, .bits = 9, .rate = 16000, .level = -6.5f},
    {.tone = 1.0f, .hz = 1480, .bend = -11, .bendMs = 80, .toneMs = 170, .bits = 9, .rate = 16000, .level = -7},
    {.tone = 1.0f, .hz = 560, .bend = -17, .bendMs = 50, .toneMs = 90, .click = 0.2f, .clickHz = 3000, .bits = 9, .rate = 16000, .level = -3.5f},
}};

constexpr std::array<const Kit*, kDrumKits> kKits = {&kEightBit, &k808, &k909, &kLofi, &kAcoustic, &kIndustrial, &kToy};

}  // namespace

const DrumSound& drumSound(int kit, int pad) noexcept {
    return (*kKits[static_cast<std::size_t>(std::clamp(kit, 0, kDrumKits - 1))])[static_cast<std::size_t>(std::clamp(pad, 0, kDrumPads - 1))];
}

// Volumes: a groove of kick, snare and hats at velocity 100 peaks between -11 (dense kits) and -6 dBFS (snappy ones).
std::vector<DevicePreset> drumPresets() {
    return {
        makePreset("8-bit", "8 位", kKit, {{"kit", 0}, {"humanize", 0}, {"volume", -3.5}}),
        makePreset("808", "808", kKit, {{"kit", 1}, {"humanize", 8}, {"room", 15}, {"volume", -5}}),
        makePreset("909", "909", kKit, {{"kit", 2}, {"humanize", 8}, {"drive", 20}, {"room", 20}, {"volume", -3.5}}),
        makePreset("Lo-fi", "低保真", kKit, {{"kit", 3}, {"humanize", 35}, {"drive", 22}, {"room", 25}, {"volume", -3.5}}),
        makePreset("Acoustic", "原声", kKit, {{"kit", 4}, {"humanize", 30}, {"room", 45}, {"volume", -3}}),
        makePreset("Industrial", "工业", kKit, {{"kit", 5}, {"humanize", 5}, {"drive", 40}, {"room", 30}, {"volume", -6.5}}),
        makePreset("Toy", "玩具", kKit, {{"kit", 6}, {"humanize", 15}, {"room", 20}, {"volume", -6}}),
    };
}

}  // namespace bitlody::chip
