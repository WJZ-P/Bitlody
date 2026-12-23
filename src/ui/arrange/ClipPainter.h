#pragma once
// Draws clips: a title strip, and below it the notes or the waveform as they are heard, with loops, fades and gain.
// The same shapes are used for hit testing, so that handles are where they are seen.
#include "core/Diff.h"
#include "core/Model.h"
#include "core/TempoMap.h"
#include "engine/MediaPool.h"
#include "ui/Overlay.h"
#include "ui/UiContext.h"
#include "ui/arrange/Effects.h"
#include "ui/arrange/TimeAxis.h"

#include <array>
#include <unordered_map>

namespace bitlody::ui::arrange {

// Where the parts of a clip are, in the coordinates of the timeline.
struct ClipShape {
    RectF box;                              // all of it
    float title = 13.0f;                    // height of the strip with the name
    RectF content() const noexcept { return {box.x + 2.0f, box.y + title + 3.0f, box.w - 4.0f, std::max(0.0f, box.h - title - 6.0f)}; }

    // Handles of audio clips, by their centre. Small clips have none.
    bool hasHandles = false;
    float fadeInX = 0.0f, fadeOutX = 0.0f, fadeY = 0.0f;
    float gainX = 0.0f, gainY = 0.0f;
    // The lower part of the right edge pulls out repetitions. Height 0: the row is too low for it.
    float loopTop = 0.0f, loopHeight = 0.0f;
};
ClipShape shapeOf(const TimeAxis& axis, const Clip& clip, float y, float height) noexcept;

// How the clip is meant to look right now.
struct ClipLook {
    int color = 0;                          // of the palette
    bool selected = false, linked = false;
    bool ghost = false;                     // exists only in the proposal of an AI
    bool leaves = false;                    // the proposal would remove or replace it
    bool titled = true;
    float dim = 1.0f;                       // below 1: it is not heard
    float handles = 0.0f;                   // 0..1, the pointer is over it
    float lift = 0.0f;                      // 0..1, held by the mouse
    double playhead = -1.0;                 // position in the song while it plays: notes light up under it
    const NoteChanges* proposedNotes = nullptr;
    ClipEffect effect;
};

class ClipPainter {
public:
    explicit ClipPainter(UiContext& ui);

    void draw(Canvas& c, const TimeAxis& axis, const Project& song, const TempoMap& tempo, const Clip& clip, const ClipShape& shape, const ClipLook& look);

    // What the edges of a clip hide, left and right of it. While the content is slipped one sees what comes in.
    void drawHidden(Canvas& c, const TimeAxis& axis, const Project& song, const TempoMap& tempo, const Clip& clip, const ClipShape& shape, int color);

    // Audio that is not in the song yet: a file on its way in.
    void drawIncoming(Canvas& c, RectF box, const std::string& name, const WaveformPeaks* peaks, Color color);

    // Where the playhead is on its way through a fade: 0..1, as the engine does it.
    static float fadeGain(float way) noexcept;

private:
    struct Pitches { Cow<MidiContent> content; int low = 60, high = 72; double used = 0.0; };
    const Pitches& pitchesOf(const Clip& clip);
    void drawNotes(Canvas& c, const TimeAxis& axis, const Clip& clip, RectF area, Color color, Color dim, const ClipLook& look);
    void drawProposedNotes(Canvas& c, const TimeAxis& axis, const Clip& clip, RectF area, const NoteChanges& changes);
    void drawWave(Canvas& c, const TimeAxis& axis, const Project& song, const TempoMap& tempo, const Clip& clip, const ClipShape& shape, Color color);
    void drawFades(Canvas& c, const TimeAxis& axis, const Clip& clip, const ClipShape& shape, const TrackColors& colors);
    void drawHandles(Canvas& c, const Clip& clip, const ClipShape& shape, const ClipLook& look, const TrackColors& colors);
    void drawTitle(Canvas& c, const Project& song, const Clip& clip, const ClipShape& shape, const ClipLook& look, Color ink);
    void drawEdgeLight(Canvas& c, RectF r, float way);
    const WaveformPeaks* peaksOf(const Project& song, MediaId id);

    UiContext& ui_;
    std::unordered_map<ClipId, Pitches> pitches_;
    std::unordered_map<MediaId, WaveformPeaksPtr> peaks_;
    double peaksAskedAt_ = -1.0;
    std::array<float, 128> loudness_{};     // how tall a peak is drawn: quiet parts stay visible
    Connection peaksReady_;
};

}  // namespace bitlody::ui::arrange
