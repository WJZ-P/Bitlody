#pragma once
// Pictures of the song for the command "look": piano roll, arrangement, spectrogram and level balance.
// They are drawn for a reader that sees the whole picture at once and cannot point at anything: flat colours,
// bar numbers, note and track names printed, no text below 14 pixels.
//
//     const auto image = drawRoll(memory->drawing(), picture);
//     const auto png = gfx::encodePng(image);
//
// All sizes are multiples of 28 pixels, because models see pictures in patches of that size. Drawing needs the
// message thread (fonts); encoding does not.
#include "api/commands/support/Reading.h"
#include "core/Model.h"
#include "dsp/Analysis.h"
#include "gfx/Canvas.h"
#include "gfx/Image.h"

#include <array>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::cmd {

// The bars along the top of a picture.
struct TimeAxis {
    BarTime time;
    Span range;
};

struct RollPicture {
    struct Note { int pitch = 60, velocity = 100; Tick start = 0, length = 0; bool muted = false; };
    struct Part { std::string name; int color = 0; std::vector<Note> notes; };      // song positions
    std::string title;
    std::vector<Part> parts;
    Key key;
    bool flats = false;
    std::vector<std::pair<int, std::string>> rows;      // drums: one row per sound, from bottom to top, instead of the piano keys
};
gfx::Image drawRoll(gfx::Resources& resources, const TimeAxis& axis, const RollPicture& picture);

struct ArrangementPicture {
    struct Block { std::string name; int color = 0; Tick start = 0, end = 0; bool muted = false, audio = false; std::vector<RollPicture::Note> notes; std::vector<Tick> repeats; };
    struct Row { std::string name; int color = 0, depth = 0; bool muted = false; std::vector<Block> blocks; };
    struct Section { std::string name; Tick start = 0, end = 0; };
    std::string title;
    std::vector<Row> rows;
    std::vector<Section> sections;
};
inline constexpr std::size_t kMostRows = 40;            // further tracks do not fit into one picture
gfx::Image drawArrangement(gfx::Resources& resources, const TimeAxis& axis, const ArrangementPicture& picture);

// The colours always stand for the same levels, so that two pictures can be compared.
inline constexpr int kSpectrogramColumns = 972, kSpectrogramRows = 364;
dsp::SpectrogramOptions spectrogramOptions();
gfx::Image drawSpectrogram(gfx::Resources& resources, const TimeAxis& axis, const std::string& title, const dsp::Spectrogram& spectrogram);

struct BalancePicture {
    struct Row {
        std::string name;
        int color = 0;
        double lufs = kSilenceDb, peakDb = kSilenceDb, pan = 0.0;       // pan: where it is heard, -1..1
        std::array<double, dsp::kNumBands> bandDb{};                    // levels of the bands, comparable between rows
    };
    std::string title;
    std::vector<Row> rows;                              // the mix first
};
gfx::Image drawBalance(gfx::Resources& resources, const BalancePicture& picture);

}  // namespace bitlody::cmd
