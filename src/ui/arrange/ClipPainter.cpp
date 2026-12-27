#include "ui/arrange/ClipPainter.h"

#include "core/AudioTime.h"
#include "devices/Param.h"
#include "engine/Engine.h"
#include "ui/controls/Paint.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <string>

namespace bitlody::ui::arrange {

namespace {

constexpr gfx::Font kTitle{gfx::Face::bold, 9.5f};
constexpr float kLoudness = 0.72f;                      // exponent of the waveform display
constexpr int kLines = 256;                             // rows of a note preview, 1.25 units each

float loud(double gain) noexcept { return static_cast<float>(std::pow(std::max(0.0, gain), static_cast<double>(kLoudness))); }

// Lighter on dark themes, darker on light ones.
Color stronger(const Theme& t, Color c, float amount) noexcept { return t.dark ? c.lighter(amount) : c.darker(amount * 0.7f); }

// Seconds of the file per tick when that is the same everywhere in the clip, otherwise 0.
double steadySpeed(const Project& song, const AudioContent& a) noexcept {
    if (a.stretch != StretchMode::off && a.bpm > 0.0) return 60.0 / a.bpm / static_cast<double>(kTicksPerBeat);
    return song.tempo.size() == 1 ? 60.0 / song.tempo.front().bpm / static_cast<double>(kTicksPerBeat) : 0.0;
}

}  // namespace

ClipShape shapeOf(const TimeAxis& axis, const Clip& clip, float y, float height) noexcept {
    const float left = axis.xOf(clip.start), right = axis.xOf(clip.end()), w = right - left;
    ClipShape s;
    s.box = w >= 4.0f ? RectF{left + 1.0f, y + 1.5f, w - 1.5f, height - 3.0f} : RectF{left, y + 1.5f, std::max(1.5f, w - 0.5f), height - 3.0f};
    s.title = height >= 34.0f ? 13.0f : 11.0f;
    const RectF b = s.box;
    if (height >= 28.0f) {
        s.loopHeight = std::clamp(b.h * 0.4f, 8.0f, 16.0f);
        s.loopTop = b.bottom() - s.loopHeight;
    }
    if (clip.type == ClipType::audio && b.w >= 32.0f && height >= 34.0f) {
        s.hasHandles = true;
        const float unit = static_cast<float>(axis.perTick());
        s.fadeInX = std::min(b.x + std::max(6.0f, static_cast<float>(clip.audio.fadeIn) * unit), b.right() - 6.0f);
        s.fadeOutX = std::max(b.right() - std::max(6.0f, static_cast<float>(clip.audio.fadeOut) * unit), b.x + 6.0f);
        s.fadeY = b.y + s.title + 5.5f;
        s.gainX = b.cx();
        s.gainY = b.bottom() - 4.0f;
    }
    return s;
}

ClipPainter::ClipPainter(UiContext& ui) : ui_(ui) {
    for (std::size_t i = 0; i < loudness_.size(); ++i) loudness_[i] = loud(static_cast<double>(i) / 127.0);
    peaksReady_ = ui_.engine().media().peaksReady.connect([this] {
        peaks_.clear();
        ui_.requestFrame();
    });
}

float ClipPainter::fadeGain(float way) noexcept { return std::sin(std::clamp(way, 0.0f, 1.0f) * 0.5f * std::numbers::pi_v<float>); }

const WaveformPeaks* ClipPainter::peaksOf(const Project& song, MediaId id) {
    // The pool looks at the file every now and then; asking it once a second is enough to notice.
    if (ui_.now - peaksAskedAt_ > 1.0) {
        peaks_.clear();
        peaksAskedAt_ = ui_.now;
    }
    const auto known = peaks_.find(id);
    if (known != peaks_.end()) return known->second.get();
    const Media* media = song.findMedia(id);
    const WaveformPeaksPtr peaks = media != nullptr ? ui_.engine().media().peaks(*media) : nullptr;
    peaks_[id] = peaks;
    return peaks.get();
}

// Lowest and highest note of a clip. Finding them takes a walk through all notes, so they are remembered.
const ClipPainter::Pitches& ClipPainter::pitchesOf(const Clip& clip) {
    Pitches& p = pitches_[clip.id];
    if (p.used == 0.0 || !p.content.same(clip.midi)) {
        p.content = clip.midi;
        p.low = 127;
        p.high = 0;
        for (const Note& n : clip.midi->notes) {
            p.low = std::min<int>(p.low, n.pitch);
            p.high = std::max<int>(p.high, n.pitch);
        }
        if (pitches_.size() > 4096)                     // of songs that are closed, mostly
            for (auto it = pitches_.begin(); it != pitches_.end();) it = it->first != clip.id && ui_.now - it->second.used > 5.0 ? pitches_.erase(it) : std::next(it);
    }
    Pitches& result = pitches_[clip.id];
    result.used = std::max(ui_.now, 1.0e-9);
    return result;
}

// ------------------------------------------------------------------------------------------- content
void ClipPainter::drawNotes(Canvas& c, const TimeAxis& axis, const Clip& clip, RectF area, Color color, Color dim, const ClipLook& look) {
    if (clip.midi->notes.empty() || area.w < 2.0f || area.h < 3.0f) return;
    const Pitches& p = pitchesOf(clip);
    const float range = static_cast<float>(std::max(p.high - p.low, 7)), middle = static_cast<float>(p.high + p.low) / 2.0f;
    const float h = std::clamp(area.h / (range + 1.0f), std::min(1.6f, area.h / 6.0f), 2.6f + std::max(0.0f, area.h - 27.0f) * 0.035f);
    const float unit = static_cast<float>(axis.perTick()), left = c.clip().x, right = c.clip().right(), radius = std::min(1.2f, h / 2.0f);
    const float boxRight = area.right();
    const Color lit = stronger(*ui_.theme, color, 0.65f);
    const double playhead = look.playhead;

    // Where many notes share a pixel, the ones that would not be seen are left out: every line remembers how far it is
    // covered. That limits the work for clips with thousands of notes.
    std::array<float, kLines> covered;
    covered.fill(-std::numeric_limits<float>::max());
    visitClipNotes(clip, [&](const Note& n, Tick start, Tick length) {
        float x0 = axis.xOf(start), x1 = x0 + std::max(1.5f, static_cast<float>(length) * unit - 0.8f);
        if (x1 < left || x0 > right) return;
        const float y = area.y + (area.h - h) * std::clamp((middle + range / 2.0f - static_cast<float>(n.pitch)) / range, 0.0f, 1.0f);
        x0 = std::max(x0, area.x);
        x1 = std::min(x1, boxRight);
        float& edge = covered[static_cast<std::size_t>(std::clamp(static_cast<int>((y - area.y) / 1.25f), 0, kLines - 1))];
        if (x1 <= edge + 0.4f) return;
        x0 = std::max(x0, edge);
        edge = x1;
        const bool sounds = playhead >= static_cast<double>(start) && playhead < static_cast<double>(start + length) && !n.muted;
        const RectF r{x0, y, x1 - x0, h};
        if (sounds) c.glow(r, radius, 4.0f, lit.withAlpha(0.5f * ui_.theme->glow));
        c.box(r, n.muted ? dim : sounds ? lit : color.fade(0.62f + 0.38f * static_cast<float>(n.velocity) / 127.0f), radius);
    });
}

void ClipPainter::drawProposedNotes(Canvas& c, const TimeAxis& axis, const Clip& clip, RectF area, const NoteChanges& changes) {
    // The notes as they would be, over the old ones: the window of the clip decides where they are.
    Clip next = clip;
    MidiContent& content = next.midi.edit();
    content.notes.clear();
    for (const Note& n : changes.added) content.notes.push_back(n);
    for (const auto& [was, will] : changes.changed) content.notes.push_back(will);
    std::sort(content.notes.begin(), content.notes.end(), noteOrder);
    const Pitches& p = pitchesOf(clip);
    const float range = static_cast<float>(std::max(p.high - p.low, 7)), middle = static_cast<float>(p.high + p.low) / 2.0f, unit = static_cast<float>(axis.perTick());
    const float h = std::clamp(area.h / (range + 1.0f), 2.2f, 4.0f);
    visitClipNotes(next, [&](const Note& n, Tick start, Tick length) {
        const float x = axis.xOf(start), w = std::max(2.0f, static_cast<float>(length) * unit - 0.8f);
        const float y = area.y + (area.h - h) * std::clamp((middle + range / 2.0f - static_cast<float>(n.pitch)) / range, 0.0f, 1.0f);
        if (c.isVisible({x, y, w, h})) c.box({x, y, w, h}, ui_.theme->ai.lighter(0.35f), h / 2.0f);
    });
}

void ClipPainter::drawWave(Canvas& c, const TimeAxis& axis, const Project& song, const TempoMap& tempo, const Clip& clip, const ClipShape& shape, Color color) {
    const RectF area = shape.content();
    const float left = std::max(area.x, c.clip().x - 2.0f), right = std::min(area.right(), c.clip().right() + 2.0f);
    if (right - left < 1.0f || area.h < 3.0f) return;
    const AudioContent& a = clip.audio;
    const WaveformPeaks* peaks = peaksOf(song, a.media);
    if (peaks == nullptr) {
        c.rect({left, area.cy() - 0.5f, right - left, 1.0f}, color.fade(0.5f));             // on its way, or the file is missing
        return;
    }
    const double speed = steadySpeed(song, a), rate = peaks->sampleRate, sign = a.reversed ? -1.0 : 1.0, clipStart = tempo.ticksToSeconds(static_cast<double>(clip.start));
    const auto frameAt = [&](float x) {
        const double tick = axis.tickAt(x) - static_cast<double>(clip.start);
        const double seconds = mappedAudio(clip) ? audioElapsed(tempo, clip, axis.tickAt(x)) : speed > 0.0 ? tick * speed : tempo.ticksToSeconds(axis.tickAt(x)) - clipStart;
        return (a.offsetSeconds + sign * seconds) * rate;
    };
    const float gain = loud(dbToGain(a.gainDb)), half = area.h * 0.5f, middle = area.cy(), unit = static_cast<float>(axis.perTick());
    const float fadeIn = static_cast<float>(a.fadeIn) * unit, fadeOut = static_cast<float>(a.fadeOut) * unit, x0 = axis.xOf(clip.start), x1 = axis.xOf(clip.end());
    const float step = std::max(1.0f, 1.5f / std::max(1.0f, c.scale()) * 1.5f);             // as fine as the screen shows
    const double limit = static_cast<double>(peaks->frames);

    // Columns sit on a raster that moves with the clip, so that the picture does not flicker while it scrolls.
    const float first = x0 + std::floor((left - x0) / step) * step;
    float up = 0.0f, down = 0.0f;
    double from = frameAt(first);
    bool begun = false;
    for (float x = first; x < right; x += step) {
        const double to = frameAt(x + step);
        float high = 0.0f, low = 0.0f;
        if (std::max(from, to) > 0.0 && std::min(from, to) < limit) {
            for (int channel = 0; channel < peaks->channels; ++channel) {
                const auto p = peaks->read(channel, std::min(from, to), std::max(from, to));
                high = std::max(high, p.high > 0 ? loudness_[static_cast<std::size_t>(p.high)] : 0.0f);
                low = std::max(low, p.low < 0 ? loudness_[static_cast<std::size_t>(std::min(127, -static_cast<int>(p.low)))] : 0.0f);
            }
            float g = gain;
            if (x - x0 < fadeIn) g *= fadeGain((x - x0) / fadeIn);
            if (x1 - x < fadeOut) g *= fadeGain((x1 - x) / fadeOut);
            high = std::min(high * g, 1.0f) * half;
            low = std::min(low * g, 1.0f) * half;
        }
        from = to;
        high = std::max(high, 0.5f);
        low = std::max(low, 0.5f);
        if (!begun) {
            up = high;
            down = low;
            begun = true;
        }
        const float l = std::max(x, area.x), w = std::min(x + step, area.right()) - l;
        if (w > 0.0f) c.trapezoid(l, w, middle - up, middle - high, middle + down, middle + low, color);
        up = high;
        down = low;
    }
}

void ClipPainter::drawFades(Canvas& c, const TimeAxis& axis, const Clip& clip, const ClipShape& shape, const TrackColors& colors) {
    // The silent end stays inside of the rounded corner.
    const float unit = static_cast<float>(axis.perTick()), top = shape.box.y + shape.title, bottom = shape.box.bottom() - 3.0f;
    const gfx::ScopedClip inside(c, {shape.box.x + 0.75f, top, std::max(0.0f, shape.box.w - 1.5f), std::max(0.0f, shape.box.h - shape.title)});
    const auto side = [&](float x, float length, bool in) {             // x: the outer end
        const RectF all{in ? x : x - length, top, length, bottom - top};
        if (length < 1.0f || !c.isVisible(all)) return;
        const int parts = std::clamp(static_cast<int>(length / 5.0f), 4, 24);
        const Color shade = ui_.theme->laneB.withAlpha(0.55f), line = colors.note.fade(0.9f);
        for (int i = 0; i < parts; ++i) {
            const float a = static_cast<float>(i) / static_cast<float>(parts), b = static_cast<float>(i + 1) / static_cast<float>(parts);
            const float ya = bottom - fadeGain(a) * (bottom - top), yb = bottom - fadeGain(b) * (bottom - top);
            if (in) {
                c.trapezoid(x + a * length, (b - a) * length, top, top, ya, yb, shade);
                c.line(x + a * length, ya, x + b * length, yb, line, 1.2f);
            } else {
                c.trapezoid(x - b * length, (b - a) * length, top, top, yb, ya, shade);
                c.line(x - b * length, yb, x - a * length, ya, line, 1.2f);
            }
        }
    };
    side(shape.box.x + 1.0f, static_cast<float>(clip.audio.fadeIn) * unit, true);
    side(shape.box.right() - 1.0f, static_cast<float>(clip.audio.fadeOut) * unit, false);
}

// ---------------------------------------------------------------------------------------- decoration
void ClipPainter::drawHandles(Canvas& c, const Clip& clip, const ClipShape& shape, const ClipLook& look, const TrackColors& colors) {
    const float on = look.handles;
    if (on < 0.02f || !shape.hasHandles) return;
    const Theme& t = *ui_.theme;
    const Color face = paint::gripColor(t).fade(on), edge = colors.clipBorder.fade(0.9f * on);
    const auto square = [&](float x, float y, float w, float h) {
        c.shadow({x - w / 2.0f, y - h / 2.0f + 1.0f, w, h}, 2.0f, 3.0f, t.shadow.fade(on));
        c.box({x - w / 2.0f, y - h / 2.0f, w, h}, edge, 2.0f);
        c.box({x - w / 2.0f + 0.75f, y - h / 2.0f + 0.75f, w - 1.5f, h - 1.5f}, face, 1.5f);
    };
    c.setSnap(false);
    square(shape.fadeInX, shape.fadeY, 7.0f, 7.0f);
    square(shape.fadeOutX, shape.fadeY, 7.0f, 7.0f);
    square(shape.gainX, shape.gainY, 11.0f, 5.0f);
    c.setSnap(true);
    if (clip.audio.gainDb != 0.0 && shape.box.w > 70.0f) {
        const std::string text = clip.audio.gainDb <= kSilenceDb ? "-inf dB" : (clip.audio.gainDb > 0.0 ? "+" : "") + juce::String(clip.audio.gainDb, 1).toStdString() + " dB";
        c.text(gfx::fonts::tiny, shape.gainX + 9.0f, shape.gainY + 3.0f, text, face);
    }
}

void ClipPainter::drawTitle(Canvas& c, const Project& song, const Clip& clip, const ClipShape& shape, const ClipLook& look, Color ink) {
    // The name of a clip that begins further left stays at the edge of the view.
    float x = std::max(shape.box.x, c.clip().x) + 5.0f;
    const float right = std::min(shape.box.right(), c.clip().right()) - 3.0f, y = shape.box.y;
    const auto sign = [&](const char* name) {
        if (right - x < 12.0f) return;
        c.icon(name, x - 1.0f, y + (shape.title - 9.0f) / 2.0f, 9.0f, ink);
        x += 11.0f;
    };
    if (look.ghost) sign("sparkle.fill");
    if (clip.muted) sign("speaker-x.fill");
    if (look.linked) sign("link-simple");
    if (clip.loop) sign("repeat");
    if (right - x < 8.0f) return;
    const std::string* name = &clip.name;
    if (name->empty() && clip.type == ClipType::audio)
        if (const Media* media = song.findMedia(clip.audio.media)) name = &media->name;
    const gfx::ScopedVerbatim literal(c);
    c.textIn(kTitle, {x, y, right - x, shape.title}, *name, ink);
}

// A light that runs once around the edge.
void ClipPainter::drawEdgeLight(Canvas& c, RectF r, float way) {
    const float around = 2.0f * (r.w + r.h), length = std::min(60.0f, around * 0.25f);
    const auto at = [&](float d) -> gfx::Point {
        d = std::fmod(d + around, around);
        if (d < r.w) return {r.x + d, r.y};
        d -= r.w;
        if (d < r.h) return {r.right(), r.y + d};
        d -= r.h;
        if (d < r.w) return {r.right() - d, r.bottom()};
        return {r.x, r.bottom() - (d - r.w)};
    };
    const float head = way * around;
    constexpr int parts = 10;
    for (int i = 0; i < parts; ++i) {
        const float a = head - length * static_cast<float>(i + 1) / static_cast<float>(parts), b = head - length * static_cast<float>(i) / static_cast<float>(parts);
        if (a < 0.0f) break;
        const auto p = at(a), q = at(b);
        c.line(p.x, p.y, q.x, q.y, ui_.theme->ai.lighter(0.5f).withAlpha(1.0f - static_cast<float>(i) / static_cast<float>(parts)), 2.2f);
    }
}

// ---------------------------------------------------------------------------------------------- clip
void ClipPainter::draw(Canvas& c, const TimeAxis& axis, const Project& song, const TempoMap& tempo, const Clip& clip, const ClipShape& whole, const ClipLook& look) {
    const Theme& t = *ui_.theme;
    const ClipEffect& fx = look.effect;
    ClipShape shape = whole;
    shape.box.x += fx.gapLeft + fx.dx;
    shape.box.w = std::max(1.0f, shape.box.w - fx.gapLeft - fx.gapRight);
    shape.box.y += fx.dy - look.lift;
    shape.fadeY += fx.dy - look.lift;
    shape.gainY += fx.dy - look.lift;
    const RectF r = shape.box;
    if (!c.isVisible(r.inset(-10.0f))) return;
    const TrackColors& col = t.track(look.color);
    const float radius = std::min({t.clipRadius, r.w / 2.0f, r.h / 2.0f});
    const gfx::ScopedAlpha dim(c, look.dim * (clip.muted ? 0.5f : 1.0f) * (look.leaves ? 0.45f : 1.0f));
    c.setDissolve(fx.missing);

    if (look.lift > 0.0f) c.shadow({r.x, r.y + 3.0f, r.w, r.h}, radius, 9.0f, t.shadow.fade(look.lift));
    if (look.selected) c.glow(r, radius, 7.0f, t.text.withAlpha(0.16f));

    // The body
    gfx::BoxStyle body;
    body.fill = look.ghost ? t.aiSoft.withAlpha(0.7f) : col.clipTop;
    body.fillBottom = look.ghost ? Color(0, 0, 0, 0) : col.clipBottom;
    body.radius = radius;
    c.box(r, body);
    const bool tiny = r.w < 7.0f;                                      // from far away only the colours count
    gfx::BoxStyle strip;
    strip.fill = look.ghost ? t.ai.withAlpha(0.85f) : col.clipHeader;
    strip.radius = radius;
    strip.corners = gfx::topCorners;
    c.box({r.x, r.y, r.w, std::min(shape.title, r.h)}, strip);

    if (!tiny) {
        const Color ink = look.ghost ? t.ai.lighter(t.dark ? 0.4f : 0.0f) : col.note;
        const RectF content = shape.content();
        // Every pass of a loop but the first is a repetition: a thin line and a notch in the title.
        if (clip.loop && clip.loopLength > 0) {
            const float unit = static_cast<float>(axis.perTick()) * static_cast<float>(clip.loopLength);
            if (unit >= 5.0f) {
                const Tick begin = clip.start - floorMod(clip.offset, clip.loopLength);
                const Tick skipped = std::max<Tick>(1, static_cast<Tick>((static_cast<double>(axis.tickAt(c.clip().x)) - static_cast<double>(begin)) / static_cast<double>(clip.loopLength)));
                for (Tick at = begin + skipped * clip.loopLength; at < clip.end(); at += clip.loopLength) {
                    const float x = axis.xOf(at);
                    if (x > c.clip().right()) break;
                    if (at <= clip.start) continue;
                    c.rect({x, r.y + shape.title, 1.0f, r.h - shape.title}, col.note.fade(0.28f));
                    c.box({x - 1.5f, r.y + shape.title - 3.0f, 4.0f, 3.0f}, col.clipTitle.fade(0.55f), 1.0f);
                }
            }
        }
        if (clip.type == ClipType::midi) {
            drawNotes(c, axis, clip, content, ink, look.ghost ? t.ai.fade(0.5f) : col.noteDim, look);
            if (look.proposedNotes != nullptr) drawProposedNotes(c, axis, clip, content, *look.proposedNotes);
        } else {
            drawWave(c, axis, song, tempo, clip, shape, ink.fade(0.92f));
            drawFades(c, axis, clip, shape, col);
        }
        if (look.titled) drawTitle(c, song, clip, shape, look, look.ghost ? t.textOnAccent : col.clipTitle);
    }
    if (look.leaves) c.stripes(r, t.ai.withAlpha(0.35f), Color(0, 0, 0, 0), 8.0f, 0.0f, radius);

    // Outlines, from the quiet to the loud ones
    if (look.ghost) c.outline(r, t.ai, radius, 1.0f);
    if (fx.hit > 0.01f) c.box(r, stronger(t, col.note, 0.5f).withAlpha(0.22f * fx.hit), radius);
    if (fx.marked) {
        c.outline(r, t.ai, radius, 1.5f);
        if (fx.run < 1.0f) drawEdgeLight(c, r, fx.run);
    }
    if (look.selected) c.outline(r, t.text.withAlpha(0.92f), radius, 1.5f);
    if (fx.outline > 0.01f) {
        c.glow(r, radius, 8.0f, fx.outlineColor.withAlpha(0.5f * fx.outline));
        c.outline(r, fx.outlineColor.withAlpha(fx.outline), radius, 2.0f);
    }
    drawHandles(c, clip, shape, look, col);
    c.setDissolve(0.0f);
}

void ClipPainter::drawHidden(Canvas& c, const TimeAxis& axis, const Project& song, const TempoMap& tempo, const Clip& clip, const ClipShape& shape, int color) {
    if (clip.loop) return;                                              // a loop has no more than what repeats
    const TrackColors& col = ui_.theme->track(color);
    Clip all = clip;                                                    // the same clip as wide as its content
    if (clip.type == ClipType::midi) {
        Tick end = 0;
        for (const Note& n : clip.midi->notes) end = std::max(end, n.start + n.length);
        all.start = clip.start - clip.offset;
        all.offset = 0;
        all.length = std::max(end, clip.offset + clip.length);
    } else {
        const Media* media = song.findMedia(clip.audio.media);
        const double speed = steadySpeed(song, clip.audio) > 0.0 ? steadySpeed(song, clip.audio) : 60.0 / tempo.bpmAt(static_cast<double>(clip.start)) / static_cast<double>(kTicksPerBeat);
        if (media == nullptr) return;
        const double before = clip.audio.reversed ? media->seconds() - clip.audio.offsetSeconds : clip.audio.offsetSeconds;
        all.start = clip.start - static_cast<Tick>(before / speed);
        all.length = std::max(static_cast<Tick>(media->seconds() / speed), clip.end() - all.start);
        all.audio.offsetSeconds = clip.audio.reversed ? media->seconds() : 0.0;
        all.audio.fadeIn = all.audio.fadeOut = 0;
    }
    ClipShape wide = shape;
    wide.box.x = axis.xOf(all.start) + 1.0f;
    wide.box.w = axis.xOf(all.end()) - axis.xOf(all.start) - 1.5f;
    const float outer = 1.0e6f;
    for (const RectF side : {RectF{-outer, shape.box.y, outer + shape.box.x - 1.0f, shape.box.h}, RectF{shape.box.right() + 1.0f, shape.box.y, outer, shape.box.h}}) {
        const gfx::ScopedClip outside(c, side);
        if (c.clip().empty() || !c.isVisible(wide.box)) continue;
        c.box(wide.box, col.clipHeader.withAlpha(0.16f), ui_.theme->clipRadius);
        if (clip.type == ClipType::midi) drawNotes(c, axis, all, wide.content(), col.note.fade(0.42f), col.noteDim.fade(0.4f), {});
        else drawWave(c, axis, song, tempo, all, wide, col.note.fade(0.36f));
        c.outline(wide.box, col.clipHeader.withAlpha(0.45f), ui_.theme->clipRadius, 1.0f);
    }
}

void ClipPainter::drawIncoming(Canvas& c, RectF box, const std::string& name, const WaveformPeaks* peaks, Color color) {
    const Theme& t = *ui_.theme;
    c.box(box, color.withAlpha(0.28f), t.clipRadius);
    gfx::BoxStyle strip;
    strip.fill = color.withAlpha(0.85f);
    strip.radius = t.clipRadius;
    strip.corners = gfx::topCorners;
    c.box({box.x, box.y, box.w, 13.0f}, strip);
    const gfx::ScopedVerbatim literal(c);
    c.textIn(kTitle, {box.x + 5.0f, box.y, std::max(0.0f, box.w - 8.0f), 13.0f}, name, paint::onFill(t, color));
    if (peaks != nullptr && peaks->frames > 0 && box.w > 6.0f) {
        const RectF in{box.x + 2.0f, box.y + 16.0f, box.w - 4.0f, box.h - 19.0f};
        const float left = std::max(in.x, c.clip().x), right = std::min(in.right(), c.clip().right());
        const double perUnit = static_cast<double>(peaks->frames) / static_cast<double>(in.w);
        for (float x = left; x < right; x += 2.0f) {
            const auto p = peaks->read(0, (x - in.x) * perUnit, (x + 2.0f - in.x) * perUnit);
            const float up = std::max(0.5f, (p.high > 0 ? loudness_[static_cast<std::size_t>(p.high)] : 0.0f) * in.h * 0.5f);
            const float down = std::max(0.5f, (p.low < 0 ? loudness_[static_cast<std::size_t>(std::min(127, -static_cast<int>(p.low)))] : 0.0f) * in.h * 0.5f);
            c.rect({x, in.cy() - up, 1.5f, up + down}, color.lighter(0.4f).withAlpha(0.9f));
        }
    }
    c.outline(box, color, t.clipRadius, 1.5f);
}

}  // namespace bitlody::ui::arrange
