// How the waveform view looks and what it says; what it does is in WaveView.cpp.
#include "ui/audioclip/WaveView.h"

#include "api/Session.h"
#include "engine/Engine.h"
#include "ui/Overlay.h"
#include "ui/SongWatch.h"
#include "ui/controls/Paint.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::audioclip {

namespace fonts = gfx::fonts;

namespace {

constexpr float kHandle = 7.0f, kGainWidth = 11.0f, kGainHeight = 5.0f;
constexpr gfx::Font kTitle{gfx::Face::bold, 9.5f};

// The step of a scale in seconds, so that its texts have room.
double niceStep(double least) noexcept {
    static constexpr double kParts[] = {1.0, 2.0, 5.0};
    for (double unit = 1.0e-6; unit < 0.9; unit *= 10.0)
        for (const double s : kParts)
            if (s * unit >= least) return s * unit;
    static constexpr double kLong[] = {1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0, 600.0, 1800.0, 3600.0};
    for (const double s : kLong)
        if (s >= least) return s;
    return 7200.0;
}

int decimalsFor(double step) noexcept {
    int n = 0;
    for (double s = step; s < 0.999 && n < 6; s *= 10.0) ++n;
    return n;
}

std::string lengthText(double seconds) { return seconds < 1.0 ? edit::numberText(seconds * 1000.0, seconds < 0.01 ? 1 : 0) + " ms" : edit::numberText(seconds, 2) + " s"; }

}  // namespace

// ------------------------------------------------------------------------------------------- frame
void WaveView::draw(Canvas& c) {
    const Theme& t = theme();
    const RectF ground{0.0f, kRuler + 2.0f, area().w, area().h - kRuler - 2.0f};
    c.box(ground, paint::screen(t), t.controlRadius);
    if (model_.clip() == nullptr) return;
    const Shown s = shown();
    const Shape shape = shapeOf(s);
    drawRuler(c, shape);
    {
        const gfx::ScopedClip inside(c, ground);
        const TrackColors& col = t.track(model_.color());
        const RectF window{shape.left, strip().y, shape.right - shape.left, kStrip + waves().h};
        const gfx::ScopedAlpha dim(c, model_.clip()->muted ? 0.5f : 1.0f);
        gfx::BoxStyle body;
        body.fill = col.clipTop;
        body.fillBottom = col.clipBottom;
        body.radius = t.clipRadius;
        c.box(window, body);
        drawLines(c);
        if (model_.recording() == AudioModel::Recording::missing) {
            drawMissing(c);
        } else {
            c.setDissolve(1.0f - appear_.easeOut());
            drawWave(c, s);
            c.setDissolve(0.0f);
        }
        drawFades(c, s, shape);
        drawSelection(c);
        drawCuts(c);
        drawAnchors(c);
        drawWindow(c, shape);
        drawHandles(c, s, shape);
        drawProposal(c);
        drawScale(c);
        if (ripple_.linear() < 1.0f) {
            const float p = ripple_.linear();
            const RectF at = rippleY_ < waves().y ? strip() : waves();
            c.ripple(at, 0.0f, rippleX_, rippleY_, 3.0f + 46.0f * ripple_.easeOut(), 5.0f, t.text.withAlpha(0.28f * (1.0f - p * p)));
        }
    }
    drawPlayhead(c);
}

double WaveView::secondsBetween(Tick from, Tick to) const { return model_.tempo().ticksToSeconds(static_cast<double>(to)) - model_.tempo().ticksToSeconds(static_cast<double>(from)); }

void WaveView::drawRuler(Canvas& c, const Shape& shape) {
    const Theme& t = theme();
    const RectF r{0.0f, 0.0f, area().w, kRuler};
    c.box(r, t.inset, t.controlRadius);
    const gfx::ScopedClip clip(c, r);
    c.rect({shape.left, r.h - 2.0f, shape.right - shape.left, 2.0f}, t.track(model_.color()).base.withAlpha(0.75f));

    const LoopRange& loop = model_.song().loop;
    if (loop.end > loop.start) c.box({xOf(loop.start), 0.0f, xOf(loop.end) - xOf(loop.start), 3.5f}, loop.enabled ? t.loop : t.textFaint.withAlpha(0.4f), 1.5f);

    const TempoMap& tempo = model_.tempo();
    const double from = std::max(0.0, model_.time().tickAt(model_.axis.start())), to = model_.time().tickAt(model_.axis.end());
    if (to <= 0.0) return;
    int bar = tempo.barIndexAt(static_cast<Tick>(from)), every = 1;
    const float width = xOf(tempo.barStart(bar + 1)) - xOf(tempo.barStart(bar));
    while (width * static_cast<float>(every) < 30.0f && every < 4096) every *= 2;
    // Between two bar lines: where the left edge is.
    if (xOf(tempo.barStart(bar + 1)) > area().w && xOf(tempo.barStart(bar)) < -20.0f && xOf(kTicks16th) - xOf(0) > area().w) c.text(fonts::tiny, 6.0f, 13.0f, tempo.format(static_cast<Tick>(from)), t.textDim);
    for (bar -= bar % every; static_cast<double>(tempo.barStart(bar)) <= to; bar += every) {
        const Tick start = tempo.barStart(bar), beat = kTicksPerBeat * 4 / std::max(1, tempo.meterAt(start).den);
        const float x = xOf(start), perBeat = xOf(start + beat) - x;
        c.rect({x, r.h - 8.0f, 1.0f, 6.0f}, t.textFaint.withAlpha(0.6f));
        c.text(fonts::tiny, x + 4.0f, 13.0f, std::to_string(bar + 1), t.text);
        if (every > 1 || perBeat < 14.0f) continue;
        const Tick end = tempo.barStart(bar + 1), step = perBeat >= 150.0f ? beat / 4 : beat;
        int number = 1;
        for (Tick at = start + step; at < end && static_cast<double>(at) <= to; at += step, ++number) {
            const float bx = xOf(at);
            if (bx < -60.0f) continue;
            const bool whole = (at - start) % beat == 0;
            c.rect({bx, r.h - (whole ? 6.0f : 4.5f), 1.0f, whole ? 4.0f : 2.5f}, t.textFaint.withAlpha(whole ? 0.5f : 0.3f));
            if (perBeat < 36.0f) continue;
            const auto beats = static_cast<int>((at - start) / beat) + 1;
            std::string text = std::to_string(bar + 1) + "." + std::to_string(beats);
            if (!whole) text += "." + std::to_string(static_cast<int>((at - start) % beat / step) + 1);
            c.text(fonts::tiny, bx + 4.0f, 13.0f, text, whole ? t.textDim : t.textFaint);
        }
    }
}

void WaveView::drawLines(Canvas& c) {
    const Theme& t = theme();
    const RectF w = waves();
    const ClipTime& time = model_.time();
    grid_.visitLines(model_.tempo(), time.tickAt(model_.axis.start()), time.tickAt(model_.axis.end()), [&](Tick at, SongGrid::Line kind) {
        const float x = xOf(at);
        if (x < -1.0f || x > w.w) return;
        const float strength = kind == SongGrid::Line::bar ? 0.13f : kind == SongGrid::Line::beat ? 0.07f : 0.035f;
        c.rect({x, w.y, 1.0f, w.h}, t.text.withAlpha(strength));
    });
    // Full scale, half of it (-6 dB) and silence.
    for (const RectF& lane : lanes()) {
        c.rect({0.0f, lane.cy() - 0.5f, w.w, 1.0f}, t.text.withAlpha(0.08f));
        const float half = lane.h * 0.25f * model_.zoomY();
        if (lane.h < 56.0f || half > lane.h * 0.5f) continue;
        for (const float side : {-1.0f, 1.0f}) c.rect({0.0f, lane.cy() + side * half - 0.5f, w.w, 1.0f}, t.text.withAlpha(0.035f));
    }
}

void WaveView::drawAnchors(Canvas& c) {
    const Clip& clip = *model_.clip();
    const Tick period = clip.loop ? clip.loopLength : 0;
    if (clip.audio.warp.empty() && period <= 0) return;
    const auto& time = model_.time();
    const Tick from = std::max(clip.start, static_cast<Tick>(std::floor(time.tickAt(model_.axis.start()))));
    const Tick to = std::min(clip.end(), static_cast<Tick>(std::ceil(time.tickAt(model_.axis.end()))));
    const Tick origin = clip.start - clip.offset;
    Tick base = period > 0 ? from - floorMod(from - origin, period) : origin;
    const RectF w = waves();
    if (period > 0 && time.passSeconds() < model_.axis.perUnit() * 3.0) return;
    for (; base < to; base += period) {
        if (base > clip.start && base >= from) c.rect({xOf(base), w.y, 1.0f, w.h}, theme().loop.withAlpha(0.8f));
        const auto& points = clip.audio.warp;
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            const Tick tick = base + points[i].at;
            if (tick >= to || (period > 0 && tick >= base + period)) break;
            if (tick < from) continue;
            const float x = xOf(tick);
            c.rect({x - 0.5f, w.y, 1.0f, w.h}, theme().accent.withAlpha(0.7f));
            c.circle(x, w.y + 5.0f, 3.0f, theme().accent);
        }
        if (period <= 0) break;
    }
}

void WaveView::drawWave(Canvas& c, const Shown& s) {
    const Theme& t = theme();
    if (model_.picture.isEmpty()) return;
    WaveLook look;
    look.begin = s.begin;
    look.end = s.end;
    look.fadeIn = s.fadeIn;
    look.fadeOut = s.fadeOut;
    look.gain = static_cast<float>(dbToGain(static_cast<double>(s.gainDb)));
    look.zoom = model_.zoomY();
    look.inside = t.track(model_.color()).note;
    look.outside = t.textFaint.withAlpha(0.6f);
    look.over = t.danger;
    const auto all = lanes();
    const int channels = model_.picture.channels();
    for (std::size_t i = 0; i < all.size(); ++i) {
        model_.picture.draw(c, model_.axis, all[i], all.size() > 1 ? static_cast<int>(i) : channels > 1 ? -1 : 0, look);
        if (all.size() > 1) c.text(fonts::tiny, 6.0f, all[i].y + 9.0f, i == 0 ? "L" : "R", t.textFaint.withAlpha(0.8f));
    }
    // Played the other way round: the picture turns over from the middle.
    if (!turn_.done()) {
        const float left = std::max(0.0f, model_.axis.xOf(s.begin)), right = std::min(area().w, model_.axis.xOf(s.end));
        if (right > left) c.wipe({left, waves().y, right - left, waves().h}, turn_.easeOut(), t.track(model_.color()).clipTop, Canvas::Wipe::fromCentre);
    }
}

void WaveView::drawFades(Canvas& c, const Shown& s, const Shape& shape) {
    const Theme& t = theme();
    const RectF w = waves();
    const Color shade = paint::screen(t).withAlpha(0.6f), line = t.track(model_.color()).note.fade(0.9f);
    const auto side = [&](double length, bool in) {
        const float inner = in ? model_.axis.xOf(s.begin + length) : model_.axis.xOf(s.end - length), outer = in ? shape.left : shape.right;
        const float left = std::min(inner, outer), width = std::abs(inner - outer);
        if (width < 1.0f || !c.isVisible({left, w.y, width, w.h})) return;
        const int parts = std::clamp(static_cast<int>(width / 5.0f), 6, 48);
        const auto yAt = [&](float way) { return w.bottom() - fadeGain(static_cast<double>(way)) * w.h; };
        for (int i = 0; i < parts; ++i) {
            const float a = static_cast<float>(i) / static_cast<float>(parts), b = static_cast<float>(i + 1) / static_cast<float>(parts);
            const float ya = yAt(in ? a : 1.0f - a), yb = yAt(in ? b : 1.0f - b);
            c.trapezoid(left + a * width, (b - a) * width, w.y, w.y, ya, yb, shade);
            c.line(left + a * width, ya, left + b * width, yb, line, 1.3f);
        }
    };
    if (s.fadeIn > 0.0) side(s.fadeIn, true);
    if (s.fadeOut > 0.0) side(s.fadeOut, false);
}

void WaveView::drawSelection(Canvas& c) {
    if (model_.selection.empty()) return;
    const Theme& t = theme();
    const float left = xOf(model_.selection.start), right = xOf(model_.selection.end);
    const RectF r{left, waves().y, right - left, waves().h};
    if (!c.isVisible(r)) return;
    c.rect(r, t.accent.withAlpha(0.15f));
    for (const auto& [x, grip] : {std::pair{left, Grip::rangeStart}, std::pair{right, Grip::rangeEnd}}) c.rect({x - 0.5f, r.y, over_ == grip || held_ == grip ? 2.0f : 1.0f, r.h}, t.accent.withAlpha(over_ == grip || held_ == grip ? 1.0f : 0.7f));
}

void WaveView::drawCuts(Canvas& c) {
    if (!model_.showsCuts) return;
    const Theme& t = theme();
    const RectF w = waves();
    const auto& cuts = model_.cuts();
    const ClipTime& time = model_.time();
    const auto count = static_cast<int>(cuts.size());
    // Numbers of the pieces from left to right, as long as there is room.
    float before = std::max(0.0f, xOf(model_.clip()->start));
    const bool backwards = model_.clip()->audio.reversed;
    for (int k = 0; k <= count; ++k) {
        const int i = backwards ? count - 1 - k : k;            // cuts are in the order of the file
        const float x = k < count ? model_.axis.xOf(time.filePlace(cuts[static_cast<std::size_t>(i)])) : std::min(w.w, xOf(model_.clip()->end()));
        if (x - before > 24.0f && x > 0.0f && before < w.w) c.text(fonts::tiny, std::max(before, 0.0f) + 6.0f, w.y + 28.0f, std::to_string(k + 1), t.text.withAlpha(0.55f));
        before = x;
        if (k == count || x < -8.0f || x > w.w + 8.0f) continue;
        const bool lit = cut_ == i;
        const float glow = static_cast<std::size_t>(i) < cutGlow_.size() ? cutGlow_[static_cast<std::size_t>(i)] : 0.0f;
        const Color ink = t.accent.lighter(0.5f * glow);
        if (glow > 0.0f) c.glow({x - 1.0f, w.y, 2.0f, w.h}, 1.0f, 7.0f, t.accent.withAlpha(0.5f * glow * t.glow));
        c.rect({x - 0.5f, w.y, lit ? 2.0f : 1.34f, w.h}, ink.withAlpha(lit ? 1.0f : 0.8f + 0.2f * glow));
        c.trapezoid(x - 4.0f, 4.0f, w.y, w.y, w.y, w.y + 6.0f, ink);
        c.trapezoid(x, 4.0f, w.y, w.y, w.y + 6.0f, w.y, ink);
    }
}

// The title of the clip and its two ends hold the part of the recording that is heard like a frame.
void WaveView::drawWindow(Canvas& c, const Shape& shape) {
    const Theme& t = theme();
    const TrackColors& col = t.track(model_.color());
    const RectF s = strip(), w = waves();
    const float width = shape.right - shape.left;
    const auto light = [&](Grip grip) { return held_ == grip ? 0.3f : over_ == grip ? 0.18f : 0.0f; };
    const auto lit = [&](Color base, float amount) { return t.dark ? base.lighter(amount) : base.darker(amount * 0.6f); };

    gfx::BoxStyle title;
    title.fill = lit(col.clipHeader, 0.12f * lift_ + (held_ == Grip::slip ? 0.1f : 0.0f));
    title.radius = t.clipRadius;
    title.corners = gfx::topCorners;
    c.box({shape.left, s.y, width, s.h}, title);
    const auto end = [&](float x, Grip grip) {
        c.rect({x, w.y, shape.bar, w.h}, lit(col.clipHeader, light(grip)));
        if (shape.bar < 4.0f) return;
        const float h = std::min(22.0f, w.h * 0.3f);
        c.box({x + shape.bar / 2.0f - 0.75f, w.cy() - h / 2.0f, 1.5f, h}, col.clipTitle.withAlpha(over_ == grip || held_ == grip ? 0.95f : 0.5f), 0.75f);
    };
    end(shape.left, Grip::start);
    end(shape.right - shape.bar, Grip::end);

    // Name and length; in the middle something to take hold of.
    const float left = std::max(0.0f, shape.left) + 8.0f, right = std::min(area().w, shape.right) - 8.0f;
    const Clip& clip = *model_.clip();
    const std::string length = lengthText(secondsBetween(clip.start, clip.end()));
    const float tail = c.measure(fonts::tiny, length);
    const float middle = (left + right) / 2.0f;
    const bool grip = right - left > 180.0f;
    if (right - left > tail + 60.0f) c.text(fonts::tiny, right, s.y + 11.5f, length, col.clipTitle.withAlpha(0.7f), Align::right);
    if (right > left) {
        float x = left;
        const auto sign = [&](const char* name) {
            if (right - x < 20.0f) return;
            c.icon(name, x - 1.0f, s.y + 3.5f, 10.0f, col.clipTitle);
            x += 13.0f;
        };
        if (clip.muted) sign("speaker-x.fill");
        if (clip.audio.reversed) sign("arrow-bend-up-left");
        const std::string* name = &clip.name;
        if (name->empty() && model_.media() != nullptr) name = &model_.media()->name;
        c.textIn(kTitle, {x, s.y, std::max(0.0f, (grip ? middle - 20.0f : right - tail - 8.0f) - x), s.h}, *name, col.clipTitle);
    }
    if (grip)
        for (int i = -2; i <= 2; ++i) c.rect({middle + static_cast<float>(i) * 4.0f - 0.5f, s.y + 5.0f, 1.0f, s.h - 10.0f}, col.clipTitle.withAlpha(0.35f + 0.5f * lift_));

    const float ai = ui.watch->aiGlow(clip.id), flash = undone_;
    const RectF whole{shape.left, s.y, width, s.h + w.h};
    if (ai > 0.0f) {
        c.glow(whole, t.clipRadius, 9.0f, t.ai.withAlpha(0.5f * ai * t.glow));
        c.outline(whole, t.ai.withAlpha(ai), t.clipRadius, 1.5f);
    }
    if (flash > 0.0f) c.outline(whole, t.text.withAlpha(0.75f * flash), t.clipRadius, 1.5f);
    if (snap_ > 0.0f && line_) c.rect({xOf(*line_) - 0.5f, s.y, 1.5f, s.h + w.h}, t.accent.withAlpha(snap_));
}

void WaveView::drawHandles(Canvas& c, const Shown& s, const Shape& shape) {
    if (shape.tiny) return;
    const Theme& t = theme();
    const RectF w = waves();
    const Color edge = t.track(model_.color()).clipBorder;
    const auto grip = [&](float x, float y, float width, float height, Grip kind, bool used) {
        const bool lit = over_ == kind || held_ == kind;
        const float on = lit ? 1.0f : std::max(used ? 0.85f : 0.45f, static_cast<float>(handles_) * 0.85f), more = lit ? 1.0f : 0.0f;
        const RectF r{x - width / 2.0f - more / 2.0f, y - height / 2.0f - more / 2.0f, width + more, height + more};
        c.shadow({r.x, r.y + 1.0f, r.w, r.h}, 2.0f, 3.0f, t.shadow.fade(on));
        c.box(r, edge.withAlpha(0.9f * on), 2.0f);
        c.box(r.inset(0.75f), (lit ? t.accent : paint::gripColor(t)).fade(on), 1.5f);
    };
    c.setSnap(false);
    const float top = w.y + 6.0f + kHandle / 2.0f;
    const AudioContent& a = model_.clip()->audio;
    grip(shape.fadeInX, top, kHandle, kHandle, Grip::fadeIn, a.fadeIn > 0);
    grip(shape.fadeOutX, top, kHandle, kHandle, Grip::fadeOut, a.fadeOut > 0);
    grip(shape.gainX, w.bottom() - 5.0f, kGainWidth, kGainHeight, Grip::gain, s.gainDb != 0.0f);
    c.setSnap(true);
    if (s.gainDb != 0.0f || over_ == Grip::gain) {
        const std::string text = gainText(static_cast<double>(s.gainDb));
        const float x = shape.gainX + 10.0f, width = c.measure(fonts::tiny, text);
        c.box({x, w.bottom() - 11.0f, width + 6.0f, 11.0f}, paint::screen(t).withAlpha(0.55f), 2.0f);
        c.text(fonts::tiny, x + 3.0f, w.bottom() - 2.0f, text, t.text);
    }
}

// What a proposal would make of the clip.
void WaveView::drawProposal(Canvas& c) {
    const Clip& now = *model_.clip();
    if (!ui.watch->isProposed(now.id)) return;
    const Theme& t = theme();
    const RectF s = strip(), w = waves();
    const Project& song = *ui.watch->proposed();
    const Clip* next = song.findClip(now.id);
    std::vector<std::string> lines;
    float left = xOf(now.start), right = xOf(now.end());
    if (next == nullptr) {
        lines.push_back(ui.tr("AI would delete this clip", "AI 建议删除这个片段"));
        c.stripes({left, w.y, right - left, w.h}, t.ai.withAlpha(0.16f), t.ai.withAlpha(0.05f), 10.0f);
    } else if (next->type == ClipType::audio && model_.media() != nullptr) {
        const ClipTime time(std::make_shared<TempoMap>(song), *next, model_.time().seconds());
        if (next->audio.reversed == now.audio.reversed) {
            left = model_.axis.xOf(time.begin());
            right = model_.axis.xOf(time.end());
        }
        const AudioContent &a = now.audio, &b = next->audio;
        const auto changed = [&](const char* en, const char* zh, const std::string& before, const std::string& after) {
            if (before != after) lines.push_back(std::string(ui.tr(en, zh)) + " " + before + " \xE2\x86\x92 " + after);
        };
        changed("Start", "起点", model_.tempo().format(now.start), TempoMap(song).format(next->start));
        changed("Gain", "增益", gainText(a.gainDb), gainText(b.gainDb));
        changed("Pitch", "移调", edit::numberText(a.semitones, 2), edit::numberText(b.semitones, 2));
        changed("Tempo", "素材速度", edit::numberText(a.bpm, 1), edit::numberText(b.bpm, 1));
        if (a.stretch != b.stretch) lines.push_back(ui.tr("Other way of following the tempo", "改变跟随速度的方式"));
        if (a.reversed != b.reversed) lines.push_back(b.reversed ? ui.tr("Reversed", "反向播放") : ui.tr("No longer reversed", "取消反向"));
        if (a.fadeIn != b.fadeIn || a.fadeOut != b.fadeOut) lines.push_back(ui.tr("Other fades", "改变淡化"));
        if (now.muted != next->muted) lines.push_back(next->muted ? ui.tr("Muted", "静音") : ui.tr("Unmuted", "取消静音"));
    }
    const RectF ghost{left, s.y, std::max(2.0f, right - left), s.h + w.h};
    c.box(ghost, t.ai.withAlpha(0.08f), t.clipRadius);
    c.outline(ghost, t.ai.withAlpha(0.9f), t.clipRadius, 1.5f);
    if (lines.empty()) return;
    float width = 0.0f;
    for (const auto& line : lines) width = std::max(width, c.measure(fonts::small, line));
    const RectF note{std::clamp(ghost.right() - width - 34.0f, 6.0f, std::max(6.0f, area().w - width - 34.0f)), w.y + 18.0f, width + 28.0f, static_cast<float>(lines.size()) * 15.0f + 8.0f};
    c.box(note, t.popup.withAlpha(0.94f), t.controlRadius);
    c.outline(note, t.ai.withAlpha(0.6f), t.controlRadius);
    c.icon("sparkle.fill", note.x + 6.0f, note.y + 6.0f, 11.0f, t.ai);
    for (std::size_t i = 0; i < lines.size(); ++i) c.text(fonts::small, note.x + 21.0f, note.y + 15.0f + static_cast<float>(i) * 15.0f, lines[i], t.text);
}

void WaveView::drawPlayhead(Canvas& c) {
    const Theme& t = theme();
    const auto head = model_.playhead();
    const bool audition = model_.audition.isPlaying(), playing = ui.engine().transport().playing || audition;
    const RectF body{0.0f, kRuler, area().w, area().h - kRuler - kScale};
    std::optional<double> place;
    if (const auto seconds = model_.audition.seconds(); seconds && !model_.audition.songTick()) place = model_.time().filePlace(*seconds);     // the whole file
    else if (head) place = model_.time().placeAt(*head);

    // The line under the pointer, to aim with.
    if (mouseX_ >= 0.0f && isHovered() && !drag_.active() && (over_ == Grip::wave || over_ == Grip::ruler)) {
        c.setSnap(false);
        c.rect({mouseX_ - 0.5f, body.y, 1.0f, body.h}, t.text.withAlpha(0.22f));
        c.setSnap(true);
    }
    if (!place) return;
    const float x = model_.axis.xOf(*place);
    if (x < -20.0f || x > area().w + 6.0f) return;
    const Color color = audition ? t.accent : ui.engine().transport().recording ? t.record : t.playhead;
    c.setSnap(false);
    if (playing) c.gradient({x - 16.0f, body.y, 16.0f, body.h}, color.withAlpha(0.0f), color.withAlpha(0.2f), true);
    c.rect({x - 0.75f, body.y - 9.0f, 1.5f, body.h + 9.0f}, color);
    c.box({x - 4.5f, 5.0f, 9.0f, 9.0f}, color, 3.0f);
    c.setSnap(true);
}

void WaveView::drawScale(Canvas& c) {
    const Theme& t = theme();
    const RectF r{0.0f, area().h - kScale, area().w, kScale};
    c.rect({0.0f, r.y, r.w, 1.0f}, t.text.withAlpha(0.06f));
    const WaveAxis& axis = model_.axis;
    const double step = niceStep(axis.perUnit() * 74.0), minor = step / 5.0;
    const int decimals = decimalsFor(step);
    const ClipTime& time = model_.time();
    // Seconds of the file: they run backwards when the clip does.
    const double a = std::max(0.0, std::min(time.filePlace(axis.start()), time.filePlace(axis.end()))), b = std::min(time.seconds(), std::max(time.filePlace(axis.start()), time.filePlace(axis.end())));
    if (b <= a) return;
    const auto first = static_cast<std::int64_t>(std::floor(a / minor)), last = static_cast<std::int64_t>(std::ceil(b / minor));
    for (std::int64_t i = first; i <= last && i - first < 4000; ++i) {
        const double at = static_cast<double>(i) * minor;
        if (at < -1.0e-9 || at > time.seconds() + 1.0e-9) continue;
        const float x = axis.xOf(time.filePlace(at));
        const bool big = i % 5 == 0;
        c.rect({x, r.y, 1.0f, big ? 5.0f : 2.5f}, t.textFaint.withAlpha(big ? 0.7f : 0.35f));
        if (big && x > -40.0f) c.text(fonts::tiny, x + 4.0f, r.y + 11.0f, timeText(at, decimals), t.textFaint);
    }
}

void WaveView::drawMissing(Canvas& c) {
    const Theme& t = theme();
    const RectF w = waves();
    const std::string name = model_.media() != nullptr ? model_.media()->file : std::string();
    const float width = std::min(w.w - 20.0f, std::max(220.0f, c.measure(fonts::small, name) + 60.0f)), left = w.cx() - width / 2.0f;
    c.box({left, w.cy() - 28.0f, width, 56.0f}, t.popup.withAlpha(0.9f), t.panelRadius);
    c.icon("warning.fill", left + 14.0f, w.cy() - 9.0f, 18.0f, t.warn);
    c.textIn(fonts::strong, {left + 42.0f, w.cy() - 20.0f, width - 50.0f, 18.0f}, ui.tr("The audio file is missing", "找不到音频文件"), t.text);
    c.textIn(fonts::small, {left + 42.0f, w.cy() + 1.0f, width - 50.0f, 16.0f}, name, t.textDim);
}

// ------------------------------------------------------------------------------------------- texts
std::string WaveView::valueText() const {
    const Clip& c = *model_.clip();
    const AudioContent& a = c.audio;
    switch (held_) {
        case Grip::start: return model_.tempo().format(c.start) + " \xC2\xB7 " + timeText(a.offsetSeconds, 3);
        case Grip::end: return model_.tempo().format(c.end()) + " \xC2\xB7 " + lengthText(secondsBetween(c.start, c.end()));
        case Grip::slip: return timeText(a.offsetSeconds, 3);
        case Grip::fadeIn: return a.fadeIn > 0 ? lengthText(secondsBetween(c.start, c.start + a.fadeIn)) : ui.tr("No fade", "无淡化");
        case Grip::fadeOut: return a.fadeOut > 0 ? lengthText(secondsBetween(c.end() - a.fadeOut, c.end())) : ui.tr("No fade", "无淡化");
        case Grip::gain: return a.gainDb <= kSilenceDb ? gainText(a.gainDb) : (a.gainDb > 0.0 ? "+" : "") + edit::numberText(a.gainDb, 2) + " dB";
        case Grip::wave:
        case Grip::rangeStart:
        case Grip::rangeEnd: return lengthText(secondsBetween(model_.selection.start, model_.selection.end));
        case Grip::cut:
        case Grip::ruler:
        case Grip::none: break;
    }
    return {};
}

std::string WaveView::hintText() {
    if (model_.clip() == nullptr) return {};
    const std::string dot = " \xC2\xB7 ", slip = shortcutText("ctrl") + "+" + shortcutText("alt");
    if (drag_.dragging() && held_ != Grip::none && held_ != Grip::ruler && held_ != Grip::cut)
        return std::string(ui.tr("Clip", "片段")) + " " + valueText() + dot + ui.tr("Shift: no snapping", "Shift 不吸附") + dot + ui.tr("Esc cancels", "Esc 取消");
    const Clip& c = *model_.clip();
    switch (over_) {
        case Grip::start:
        case Grip::end:
            return std::string(over_ == Grip::start ? ui.tr("Clip start ", "片段起点 ") : ui.tr("Clip end ", "片段终点 ")) + model_.tempo().format(over_ == Grip::start ? c.start : c.end()) + dot + ui.tr("Drag to use more or less of the recording", "拖动改变用到的范围") + dot + ui.tr("Shift: no snapping", "Shift 不吸附");
        case Grip::slip: return std::string(ui.tr("Clip begins at ", "片段从素材的 ")) + timeText(c.audio.offsetSeconds, 3) + ui.tr(" of the recording", " 开始") + dot + ui.tr("Drag to slip", "拖动滑移") + dot + ui.tr("Double-click zooms to the clip", "双击放大到片段");
        case Grip::fadeIn:
        case Grip::fadeOut: {
            const bool in = over_ == Grip::fadeIn;
            const Tick length = in ? c.audio.fadeIn : c.audio.fadeOut;
            return std::string(in ? ui.tr("Fade in ", "淡入 ") : ui.tr("Fade out ", "淡出 ")) + (length > 0 ? lengthText(in ? secondsBetween(c.start, c.start + length) : secondsBetween(c.end() - length, c.end())) : ui.tr("off", "关")) + dot + ui.tr("Drag for the length", "拖动改长度") + dot + ui.tr("Double-click removes it", "双击移除");
        }
        case Grip::gain: return std::string(ui.tr("Clip gain ", "片段增益 ")) + gainText(c.audio.gainDb) + dot + ui.tr("Drag up or down", "上下拖动") + dot + ui.tr("Shift: fine", "Shift 微调") + dot + ui.tr("Double-click: 0 dB", "双击 0 dB");
        case Grip::cut: return std::string(ui.tr("Slice", "切点")) + dot + ui.tr("Drag to move", "拖动移动") + dot + ui.tr("Double-click removes it", "双击移除");
        case Grip::rangeStart:
        case Grip::rangeEnd:
        case Grip::ruler:
        case Grip::wave:
        case Grip::none: break;
    }
    if (mouseX_ < 0.0f) return {};
    const double place = model_.axis.placeAt(mouseX_), file = std::clamp(model_.time().filePlace(place), 0.0, model_.time().seconds());
    const double tick = model_.time().tickAt(place);
    std::string text = std::string(over_ == Grip::ruler ? ui.tr("Song ", "歌曲 ") : ui.tr("Waveform ", "波形 "));
    text += over_ == Grip::ruler ? model_.tempo().format(std::max<Tick>(0, static_cast<Tick>(std::llround(tick)))) : timeText(file, 3);
    text += dot + ui.tr("Click to locate", "点击定位");
    if (over_ == Grip::ruler) return text;
    text += dot + (model_.showsCuts ? ui.tr("Double-click adds a slice", "双击加切点") : ui.tr("Drag to select", "拖动选一段"));
    return text + dot + slip + ui.tr("-drag slips", " 拖动滑移");
}

}  // namespace bitlody::ui::audioclip
