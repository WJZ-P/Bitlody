#include "engine/live/Metronome.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace bitlody::engine {

namespace {

// Two resonances that ring for a few milliseconds and the short noise of the stick: a wood block.
std::vector<float> woodBlock(double sampleRate, double pitch, float peak) {
    std::vector<float> out(static_cast<std::size_t>(0.09 * sampleRate));
    std::uint32_t noise = 0x2545f491u;
    double smooth = 0.0;
    for (std::size_t i = 0; i < out.size(); ++i) {
        const double t = static_cast<double>(i) / sampleRate, turn = 2.0 * std::numbers::pi * t;
        noise = noise * 1664525u + 1013904223u;
        smooth += (static_cast<double>(static_cast<std::int32_t>(noise)) / 2147483648.0 - smooth) * 0.35;
        const double attack = std::min(1.0, t / 0.0004), end = std::min(1.0, static_cast<double>(out.size() - i) / (0.01 * sampleRate));
        const double body = std::sin(turn * pitch) * std::exp(-t / 0.014) + 0.45 * std::sin(turn * pitch * 2.41) * std::exp(-t / 0.006);
        out[i] = static_cast<float>(attack * end * (body + 0.7 * smooth * std::exp(-t / 0.0022)));
    }
    float highest = 0.0f;
    for (const float x : out) highest = std::max(highest, std::abs(x));
    for (float& x : out) x *= peak / highest;
    return out;
}

}  // namespace

void Metronome::prepare(double sampleRate) {
    silence();
    accent_ = woodBlock(sampleRate, 1568.0, 1.0f);
    normal_ = woodBlock(sampleRate, 1046.5, 0.65f);
}

void Metronome::strike(int frame, bool accent) noexcept {
    for (Voice& v : voices_) {
        if (v.click != nullptr) continue;
        v = {accent ? &accent_ : &normal_, -frame};
        return;
    }
}

void Metronome::cancel() noexcept {
    for (Voice& v : voices_)
        if (v.position <= 0) v = {};
}

void Metronome::follow(const Block& block, int latency) noexcept {
    const TempoMap& map = block.time->map;
    for (int i = 0; i < block.segmentCount; ++i) {
        const Segment& s = block.segments[static_cast<std::size_t>(i)];
        if (!s.playing) continue;
        const auto from = static_cast<Tick>(std::floor(block.slices[static_cast<std::size_t>(s.firstSlice)].tick));
        int bar = map.barIndexAt(from);
        Tick start = map.barStart(bar), beat = kTicksPerBeat * 4 / map.meterAt(from).den, at = start + floorDiv(from - start, beat) * beat;
        for (int guard = 0; guard < 256; ++guard) {
            if (const Tick next = map.barStart(bar + 1); at >= next) {
                ++bar;
                start = at = next;
                beat = kTicksPerBeat * 4 / map.meterAt(next).den;
            }
            const std::int64_t frame = block.time->frameAt(static_cast<double>(at));
            if (frame >= s.song + s.frames) break;
            if (frame >= s.song) strike(static_cast<int>(frame - s.song) + s.offset + latency, at == start);
            at += beat;
        }
    }
}

void Metronome::process(float gain, float* l, float* r, int frames) noexcept {
    for (Voice& v : voices_) {
        if (v.click == nullptr) continue;
        const int size = static_cast<int>(v.click->size());
        for (int i = std::max(0, -v.position); i < frames && v.position + i < size; ++i) {
            const float x = (*v.click)[static_cast<std::size_t>(v.position + i)] * gain;
            l[i] += x;
            r[i] += x;
        }
        v.position += frames;
        if (v.position >= size) v = {};
    }
}

}  // namespace bitlody::engine
