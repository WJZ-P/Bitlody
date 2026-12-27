#include "ui/pianoroll/NotePainter.h"

#include "core/Music.h"
#include "dsp/Oscillator.h"
#include "ui/Particles.h"
#include "ui/SongWatch.h"
#include "ui/controls/Paint.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace bitlody::ui::roll {

namespace {

float noteRadius(const Theme& theme, RectF r) noexcept { return std::min({theme.noteRadius, r.h * 0.5f, r.w * 0.5f}); }

float smooth(float t, float start, float end) noexcept {
    const float u = std::clamp((t - start) / (end - start), 0.0f, 1.0f);
    return u * u * (3.0f - 2.0f * u);
}

// Cut a rotating rectangle at the two inner corners. The three trapezoids use the same
// anti-aliased edges in the software and GL renderers, without a separate particle layer.
void chip(Canvas& c, float x, float y, float w, float h, float angle, Color colour) {
    const float cs = std::cos(angle), sn = std::sin(angle);
    gfx::Point u{cs * w * 0.5f, sn * w * 0.5f}, v{-sn * h * 0.5f, cs * h * 0.5f};
    if (u.x < 0) u = {-u.x, -u.y};
    if (v.x < 0) v = {-v.x, -v.y};
    if (u.x > v.x) std::swap(u, v);
    const float x0 = x - v.x - u.x, x1 = x - v.x + u.x, x2 = x + v.x - u.x;
    const float left = y - v.y - u.y, right = y + v.y + u.y;
    const float corner = left + 2.0f * u.y, edge = left + 2.0f * v.y * u.x / v.x;
    const float top = std::min(corner, edge), bottom = std::max(corner, edge);
    c.trapezoid(x0, x1 - x0, left, top, left, bottom, colour);
    c.trapezoid(x1, x2 - x1, top, 2*y - bottom, bottom, 2*y - top, colour);
    c.trapezoid(x2, 2*x - x0 - x2, 2*y - bottom, right, 2*y - top, right, colour);
}

// Start with actual pieces of the note, not dust sprinkled on top. Replaying a seed
// makes a frame at a given age identical regardless of frame rate or extra repaints.
void breakApart(Canvas& c, RectF b, Color fill, std::uint32_t seed, float progress, int& budget) {
    dsp::Random random(seed);
    const int cols = static_cast<int>(std::clamp(b.w / 14.0f + 0.5f, b.w < 9.0f ? 1.0f : 2.0f, 5.0f));
    const int rows = cols == 1 ? 3 : b.h >= 10.0f ? 2 : 1;
    if (budget < cols * rows) { budget = 0; return; }
    budget -= cols * rows;
    float left = 0.0f;
    for (int col = 0; col < cols; ++col) {
        const float right = col + 1 == cols ? 1.0f : (col + 1.0f + 0.19f * random.bipolar()) / cols;
        const float centre = (left + right) * 0.5f;
        float top = 0.0f;
        for (int row = 0; row < rows; ++row) {
            const float bottom = row + 1 == rows ? 1.0f : (row + 1.0f + 0.19f * random.bipolar()) / rows;
            const float mid = (top + bottom) * 0.5f;
            const float delay = 0.075f * random.unit();
            const float life = 0.74f + 0.18f * random.unit();
            const float t = std::clamp((progress - delay) / life, 0.0f, 1.0f);
            const float drift = (centre - 0.5f) * 36.0f + 16.0f * random.bipolar();
            const float kick = -26.0f + (mid - 0.5f) * 58.0f + 18.0f * random.bipolar();
            const float gravity = 85.0f + 42.0f * random.unit();
            const float spin = 3.8f * random.bipolar();
            const float tint = random.unit();
            const float split = smooth(t, 0.0f, 0.24f);
            const float fade = smooth(t, 0.34f, 1.0f);
            const float width = b.w * (right - left), height = b.h * (bottom - top);
            const float scale = (1.0f - 0.25f * split) * (1.0f - 0.65f * fade);
            const float w = scale * std::lerp(width, std::min(width, 15.0f), split);
            const float x = b.x + centre * b.w + drift * t * (2.0f - t);
            const float y = b.y + mid * b.h + t * (kick + t * gravity);
            const Color colour = fill.lighter(0.3f * tint * split).darker(0.16f * t).fade(1.0f - fade);
            if (colour.visible()) chip(c, x, y, w, height * scale, spin * t * split, colour);
            top = bottom;
        }
        left = right;
    }
}

}  // namespace

// ------------------------------------------------------------------------------------------ state
void NotePainter::songChanged() {
    others_.clear();
    for (const auto& t : roll_.song().tracks)
        if (t->type == TrackType::instrument && !t->mute && !t->clips.empty() && playsDrums(*t) == roll_.isDrums()) others_.push_back(&*t);

    const NoteChanges* before = proposed_;
    proposed_ = roll_.clip() != nullptr ? roll_.ui.watch->proposedNotes(roll_.clipId()) : nullptr;
    if (proposed_ != nullptr && before == nullptr) ghosts_.restart();
    doomed_.clear();
    if (proposed_ == nullptr) return;
    for (const auto& n : proposed_->removed) doomed_.push_back(n.id);
    for (const auto& n : proposed_->changed) doomed_.push_back(n.first.id);
    std::sort(doomed_.begin(), doomed_.end());
}

void NotePainter::tick(double dt) {
    if (roll_.ui.reducedMotion) ghosts_.finish();
    if (ghosts_.step(dt)) roll_.ui.requestFrame();
}

RectF NotePainter::areaOf(Tick songStart, Tick length, int pitch) const noexcept {
    const float x = roll_.time.toView(static_cast<double>(songStart)), w = static_cast<float>(static_cast<double>(length) * roll_.time.scale());
    return {x + 1.0f, roll_.rowTop(pitch) + 1.0f, std::max(2.0f, w - 1.5f), std::max(2.0f, roll_.rowHeight() - 2.0f)};
}

RectF NotePainter::areaOf(const Shown& s) const noexcept { return areaOf(s.start, s.length, s.note->pitch); }

std::bitset<128> NotePainter::sounding(double tick) const {
    std::bitset<128> keys;
    if (roll_.clip() == nullptr || roll_.clip()->muted || roll_.track()->mute) return keys;
    roll_.visit(tick, tick + 1.0, [&](const Shown& s) {
        if (s.heard && !s.note->muted && static_cast<double>(s.start) <= tick && static_cast<double>(s.end()) > tick && roll_.willSound(s)) keys.set(s.note->pitch);
    });
    return keys;
}

// ------------------------------------------------------------------------------------------- rows
void NotePainter::rows(Canvas& c, RectF r) const {
    const Theme& theme = *roll_.ui.theme;
    const int top = roll_.pitchAt(roll_.rows.start()), bottom = roll_.pitchAt(roll_.rows.end());
    const float h = roll_.rowHeight();
    const bool scale = roll_.highlightsScale();
    const Color line = theme.gridSub.withAlpha(0.6f);
    c.rect(r, theme.rowWhite);
    for (int pitch = top; pitch >= bottom; --pitch) {
        const float y = r.y + roll_.rowTop(pitch);
        const Color fill = !scale ? (isBlackKey(pitch) && !roll_.isDrums() ? theme.rowBlack : theme.rowWhite) : roll_.isRoot(pitch) ? theme.rowRoot : roll_.inKey(pitch) ? theme.rowWhite : theme.rowOutside;
        if (fill != theme.rowWhite) c.rect({r.x, y, r.w, h}, fill);
        c.rect({r.x, y + h - c.hairline(), r.w, c.hairline()}, line);
    }
    if (roll_.hoveredPitch >= 0) c.rect({r.x, r.y + roll_.rowTop(roll_.hoveredPitch), r.w, h}, theme.text.withAlpha(0.045f));
}

// ---------------------------------------------------------------------------------- other tracks
template <class Fn>
void NotePainter::visitOthers(double from, double to, Fn&& fn) const {
    for (const Track* track : others_) {
        for (const auto& clip : track->clips) {
            if (static_cast<double>(clip->start) >= to) break;
            if (static_cast<double>(clip->end()) <= from || clip->muted || clip->id == roll_.clipId() || clip->type != ClipType::midi || roll_.participates(clip->id)) continue;
            fn(*track, *clip);
        }
    }
}

void NotePainter::otherTracks(Canvas& c, RectF r) const {
    const bool ghosts = roll_.ui.editor().ghostNotes && !others_.empty();
    if (!ghosts && !roll_.multiClip()) return;
    const Theme& theme = *roll_.ui.theme;
    const double from = roll_.time.start(), to = roll_.time.end(), scale = roll_.time.scale();
    const float h = roll_.rowHeight(), height = std::max(2.0f, h - 2.0f);
    // Thousands of ghost notes share just 128 rows. Evaluate the animated axes once per frame.
    std::array<float, 128> tops;
    for (int pitch = 0; pitch < 128; ++pitch) tops[static_cast<std::size_t>(pitch)] = roll_.rowTop(pitch);
    if (ghosts) visitOthers(from, to, [&](const Track& track, const Clip& clip) {
        const Color color = theme.track(clip.color >= 0 ? clip.color : track.color).base.withAlpha(0.25f);
        visitClipNotes(clip, [&](const Note& n, Tick start, Tick length) {
            if (n.muted || n.pitch >= tops.size() || static_cast<double>(start) >= to || static_cast<double>(start + length) <= from) return;
            const float y = tops[n.pitch];
            if (y + h <= 0.0f || y >= r.h) return;
            const float x = static_cast<float>((static_cast<double>(start) - from) * scale);
            const float w = static_cast<float>(static_cast<double>(length) * scale);
            const RectF b{x + 1.0f + r.x, y + 1.0f + r.y, std::max(2.0f, w - 1.5f), height};
            c.box(b, color, noteRadius(theme, b));
        });
    });

    // The other selected voices are shorter than the write target, with a solid colour even
    // when several parts overlap. Muting a part should not turn it into a ghost.
    for (const auto& part : roll_.participants()) {
        if (part.clip == roll_.clip()) continue;
        const Color base = theme.track(part.track->color).base;
        const bool silent = part.track->mute || part.clip->muted;
        Roll::visitPart(part, from, to, [&](const Shown& s) {
            if (s.note->pitch >= tops.size()) return;
            const float y = tops[s.note->pitch];
            if (y + h <= 0.0f || y >= r.h) return;
            const float x = static_cast<float>((static_cast<double>(s.start) - from) * scale);
            const float w = static_cast<float>(static_cast<double>(s.length) * scale);
            const float inset = std::min(2.5f, height * 0.2f);
            const RectF b{r.x + x + 1.0f, r.y + y + 1.0f + inset, std::max(2.0f, w - 1.5f), height - 2 * inset};
            const bool selected = roll_.isSelected(part.clip->id, s.note->id);
            const Color fill = base.mix(theme.rowOutside, silent || s.note->muted ? 0.62f : selected ? 0.08f : 0.32f);
            c.box(b, fill, noteRadius(theme, b));
            if (selected) c.outline(b, theme.text.withAlpha(0.92f), noteRadius(theme, b), 1.2f);
        });
    }
}

const Roll::Part* NotePainter::participantAt(double tick, int pitch, NoteId* note) const {
    const auto& parts = roll_.participants();
    const double minimum = roll_.minimumHitTicks();
    for (auto i = parts.rbegin(); i != parts.rend(); ++i) {
        if (i->clip == roll_.clip()) continue;
        bool hit = false;
        Roll::visitPart(*i, tick - minimum, tick + 1.0, [&](const Shown& s) {
            if (s.note->pitch == pitch && s.contains(tick, minimum)) {
                hit = true;
                if (note) *note = s.note->id;
            }
        });
        if (hit) return &*i;
    }
    return nullptr;
}

std::optional<NotePainter::Other> NotePainter::otherAt(double tick, int pitch) const {
    std::optional<Other> found;
    if (roll_.multiClip()) {
        NoteId note;
        if (const auto* part = participantAt(tick, pitch, &note)) found = Other{part->track->id, part->clip->id, note};
        return found;
    }
    if (!roll_.ui.editor().ghostNotes) return found;
    visitOthers(tick, tick + 1.0, [&](const Track& track, const Clip& clip) {
        visitClipNotes(clip, [&](const Note& n, Tick start, Tick length) {
            if (n.pitch == pitch && static_cast<double>(start) <= tick && static_cast<double>(start + length) > tick) found = Other{track.id, clip.id, n.id};
        });
    });
    return found;
}

// ------------------------------------------------------------------------------------------ notes
void NotePainter::label(Canvas& c, RectF r, int pitch, Color fill) const {
    if (r.h < 9.0f || r.w < 25.0f) return;
    const auto& name = roll_.rowName(pitch);
    gfx::Font font{gfx::Face::bold, r.h > 17.0f ? 11.0f : r.h > 13.0f ? 10.0f : 9.0f};
    // A taller row does not make a short note wider. Keep the accidental and octave visible.
    if (font.size > 9.0f && c.measure(font, name) > r.w - 8.0f) font.size = 9.0f;
    c.textIn(font, r.inset(r.w < 30.0f ? 2.5f : 4.0f, 0.0f), name, paint::onFill(*roll_.ui.theme, fill).withAlpha(0.75f));
}

void NotePainter::single(Canvas& c, RectF r, int pitch, int velocity, Color base) const {
    const Theme& theme = *roll_.ui.theme;
    gfx::BoxStyle s;
    s.fill = base.mix(theme.rowOutside, 0.42f * (1.0f - static_cast<float>(velocity) / 127.0f)).lighter(0.06f);
    s.fillBottom = s.fill.darker(0.07f);
    s.radius = noteRadius(theme, r);
    c.box(r, s);
    label(c, r, pitch, s.fill);
}

void NotePainter::note(Canvas& c, const Note& n, RectF r, const Style& style, const NoteMotion::Look& look) const {
    const Theme& theme = *roll_.ui.theme;
    const Color base = theme.track(roll_.colorIndex()).base;
    const float radius = noteRadius(theme, r), lit = std::max(look.hit, style.playing ? 0.35f : 0.0f);
    if (look.born < 1.0f) c.setDissolve(1.0f - look.born);
    if (style.doomed) {                         // it would go: only its outline stays
        c.box(r, base.withAlpha(0.16f), radius);
        c.outline(r, base.withAlpha(0.55f), radius, 1.0f);
        c.rect({r.x + 2.0f, r.cy() - 0.5f, r.w - 4.0f, 1.0f}, theme.ai.withAlpha(0.8f));
        c.setDissolve(0.0f);
        return;
    }
    if (lit > 0.0f && theme.glow > 0.0f) c.glow(r, radius, 12.0f, base.withAlpha(0.8f * lit * theme.glow));

    Color fill = base.mix(theme.rowOutside, 0.42f * (1.0f - static_cast<float>(n.velocity) / 127.0f)).lighter(style.selected ? 0.35f : style.hovered ? 0.16f : 0.06f);
    if (style.muted) fill = fill.mix(theme.rowOutside, 0.72f);
    if (lit > 0.0f) fill = theme.dark ? fill.mix(Color(255, 255, 255), 0.85f * lit) : fill.mix(base.darker(0.45f), 0.9f * lit);       // away from the ground
    gfx::BoxStyle s;
    s.fill = fill;
    s.fillBottom = lit > 0.0f && theme.dark ? fill.mix(base.lighter(0.4f), 0.5f * lit) : fill.darker(0.07f);
    s.radius = radius;
    if (style.muted || roll_.multiClip()) {
        s.border = roll_.multiClip() ? theme.text.withAlpha(0.65f) : base.withAlpha(0.45f);
        s.borderWidth = 1.0f;
    }
    if (!style.heard) c.pushAlpha(0.45f);
    c.box(r, s);
    if (n.chance < 100 && r.w > 6.0f && r.h > 5.0f) {               // how often it plays: a bar along its lower edge
        const Color ink = paint::onFill(theme, fill);
        const RectF bar{r.x + 2.5f, r.bottom() - 3.0f, r.w - 5.0f, 1.5f};
        c.rect(bar, ink.withAlpha(0.18f));
        c.rect({bar.x, bar.y, bar.w * static_cast<float>(n.chance) / 100.0f, bar.h}, ink.withAlpha(0.7f));
    }
    if (!style.muted || style.selected) label(c, r, n.pitch, fill);
    if (!style.heard) c.popAlpha();

    if (look.unseen || look.ai > 0.0f) {
        c.outline(r.inset(-0.5f), theme.ai.withAlpha(look.unseen ? 0.85f : look.ai), radius + 0.5f, 1.0f);
        if (look.ai > 0.0f) {                   // a light runs along the edge once
            const float at = r.x + (r.w + 24.0f) * (1.0f - look.ai) - 12.0f;
            const gfx::ScopedClip clip(c, r.inset(-1.5f));
            c.gradient({at - 12.0f, r.y - 1.5f, 12.0f, r.h + 3.0f}, theme.ai.withAlpha(0.0f), theme.ai.withAlpha(0.75f), true);
            c.gradient({at, r.y - 1.5f, 12.0f, r.h + 3.0f}, theme.ai.withAlpha(0.75f), theme.ai.withAlpha(0.0f), true);
        }
    }
    if (style.selected) c.outline(r, theme.text.withAlpha(0.92f), radius, 1.2f);
    if (look.flash > 0.0f) c.outline(r.inset(-1.5f), Color(255, 255, 255).withAlpha(0.9f * look.flash), radius + 1.5f, 1.5f);
    if (look.mark > 0.0f) c.outline(r.inset(-2.0f), theme.accent.withAlpha(look.mark), radius + 2.0f, 2.0f);
    c.setDissolve(0.0f);
}

void NotePainter::notes(Canvas& c, RectF r) const {
    if (roll_.clip() == nullptr) return;
    const double scale = roll_.time.scale(), from = roll_.time.start(), to = roll_.time.end();
    const float h = roll_.rowHeight();
    const bool silent = roll_.clip()->muted || roll_.track()->mute;
    const bool anySelected = !roll_.selection().empty(), moving = !roll_.motion.idle();
    const TransportInfo& transport = roll_.transport;
    // Notes on their way may still come from outside, so look a little further.
    const double extra = moving ? static_cast<double>(4 * kTicksPerBeat) : 4.0 / scale;
    const auto draw = [&](const Shown& s, bool selected) {
        const NoteMotion::Look look = moving ? roll_.motion.look(s.note->id, s.pass) : NoteMotion::Look{};
        RectF b = areaOf(s).moved(r.x, r.y);
        if (moving) {
            b.x += static_cast<float>(look.start * scale);
            b.w = std::max(2.0f, b.w + static_cast<float>(look.length * scale));
            b.y -= look.pitch * h;
        }
        if (b.bottom() < r.y || b.y > r.bottom()) return;
        Style style;
        style.selected = selected;
        style.hovered = s.note->id == roll_.hovered;
        style.muted = s.note->muted || silent;
        style.heard = s.heard;
        style.doomed = !doomed_.empty() && std::binary_search(doomed_.begin(), doomed_.end(), s.note->id);
        style.playing = transport.playing && s.heard && !style.muted && static_cast<double>(s.start) <= transport.tick && static_cast<double>(s.end()) > transport.tick && roll_.willSound(s);
        note(c, *s.note, b, style, look);
    };
    roll_.visit(from - extra, to + extra, [&](const Shown& s) {
        if (!anySelected || !roll_.isSelected(s.note->id)) draw(s, false);
    });
    if (anySelected)                            // always on top
        roll_.visit(from - extra, to + extra, [&](const Shown& s) {
            if (roll_.isSelected(s.note->id)) draw(s, true);
        });

    const auto& fading = roll_.motion.dying();
    if (fading.empty() || roll_.ui.reducedMotion) return;
    const auto& theme = *roll_.ui.theme;
    const Color base = theme.track(roll_.colorIndex()).base;
    const ClipFrame& f = roll_.frame();
    int budget = 240;  // visible pieces across all notes and loop passes, at most three quads each
    for (const auto& d : fading) {
        if (budget < 2) break;
        const bool subdued = silent || d.note.muted;
        const Color fill = base.mix(theme.rowOutside, subdued ? 0.72f : 0.42f * (1.0f - d.note.velocity / 127.0f)).lighter(0.06f);
        const int first = f.loops ? f.passAt(static_cast<Tick>(from)) : 0;
        for (int pass = first; pass < f.passes(); ++pass) {
            const Tick start = f.toSong(d.note.start, pass);
            if (budget < 2 || static_cast<double>(start) >= to) break;
            if (f.loops && !f.heardAt(start)) continue;
            const Tick length = f.loops ? std::min(d.note.length, f.span - d.note.start) : d.note.length;
            const RectF b = areaOf(start, length, d.note.pitch).moved(r.x, r.y);
            if (b.right() <= r.x || b.bottom() <= r.y || b.y >= r.bottom()) continue;
            breakApart(c, b, fill, d.seed ^ static_cast<std::uint32_t>(pass) * 2654435761u, d.progress.linear(), budget);
        }
    }
}

// --------------------------------------------------------------------------------------- proposal
void NotePainter::proposal(Canvas& c, RectF r) const {
    if (proposed_ == nullptr) return;
    const Theme& theme = *roll_.ui.theme;
    const ClipFrame& f = roll_.frame();
    if (!ghosts_.done()) c.setDissolve(1.0f - ghosts_.easeOut());
    const auto ghost = [&](const Note& n) {
        for (int pass = f.loops ? f.passAt(static_cast<Tick>(roll_.time.start())) : 0; pass < f.passes(); ++pass) {
            const RectF b = areaOf(f.toSong(n.start, pass), n.length, n.pitch).moved(r.x, r.y);
            if (b.x > r.right()) break;
            if (b.right() < r.x || b.bottom() < r.y || b.y > r.bottom()) continue;
            const float radius = noteRadius(theme, b);
            c.box(b, theme.ai.withAlpha(0.22f + 0.16f * static_cast<float>(n.velocity) / 127.0f), radius);
            c.outline(b, theme.ai, radius, 1.0f);
            if (b.h >= 9.0f && b.w > 25.0f) c.textIn(gfx::Font{gfx::Face::bold, b.h > 13.0f ? 10.0f : 9.0f}, b.inset(4.0f, 0.0f), roll_.rowName(n.pitch), theme.text.withAlpha(0.75f));
        }
    };
    for (const auto& n : proposed_->added) ghost(n);
    for (const auto& n : proposed_->changed) ghost(n.second);
    c.setDissolve(0.0f);
}

void NotePainter::crumbleProposal(const NoteChanges& gone, View& view) const {
    Particles* particles = roll_.ui.particles;
    if (particles == nullptr || roll_.ui.reducedMotion || view.getParentComponent() == nullptr) return;
    const RectF origin = view.areaIn(*particles);
    int left = 24;
    const auto crumble = [&](const Note& n) {
        const RectF b = areaOf(roll_.frame().toSong(n.start, 0), n.length, n.pitch);
        if (b.x > view.area().w || b.right() < 0.0f || b.y > view.area().h || b.bottom() < 0.0f || left-- <= 0) return;
        particles->crumble(b.moved(origin.x, origin.y), roll_.ui.theme->ai);
    };
    for (const auto& n : gone.added) crumble(n);
    for (const auto& n : gone.changed) crumble(n.second);
}

}  // namespace bitlody::ui::roll
