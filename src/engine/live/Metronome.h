#pragma once
// The click of the metronome: wooden and short, higher and louder on the first beat of a bar. Follows
// tempo and meter changes, and also counts in while the song stands still.
#include "engine/graph/Transport.h"

#include <array>
#include <vector>

namespace bitlody::engine {

class Metronome {
public:
    // Not while audio runs. Computes the clicks for this sample rate.
    void prepare(double sampleRate);

    // ---- Audio thread
    // Lets the beats of a block click. latency: frames by which the song leaves the graph late.
    void follow(const Block& block, int latency) noexcept;
    // One click, `frame` frames from the start of the next process().
    void strike(int frame, bool accent) noexcept;
    void process(float gain, float* l, float* r, int frames) noexcept;      // adds. gain: peak of the accents
    // Drops clicks that have not begun yet; the others ring out.
    void cancel() noexcept;
    void silence() noexcept { voices_.fill({}); }

private:
    struct Voice { const std::vector<float>* click = nullptr; int position = 0; };     // position < 0: waits
    std::vector<float> accent_, normal_;
    std::array<Voice, 32> voices_{};
};

}  // namespace bitlody::engine
