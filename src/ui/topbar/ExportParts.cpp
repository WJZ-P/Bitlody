#include "ui/topbar/ExportParts.h"

#include "core/TempoMap.h"
#include "ui/controls/Paint.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui::topbar {

namespace fonts = gfx::fonts;

// ------------------------------------------------------------------------------------ range choice
namespace {

constexpr float kCardGap = 8.0f;

}  // namespace

void RangeChoice::setRanges(Ranges ranges) {
    if (ranges_ == ranges) return;
    ranges_ = std::move(ranges);
    if (!range().exists()) setIndex(0);
    requestFrame();
}

void RangeChoice::setIndex(int index) {
    if (index < 0 || index >= static_cast<int>(kRanges) || index == index_) return;
    index_ = index;
    requestFrame();
}

RectF RangeChoice::card(int index) const noexcept {
    const float w = (area().w - kCardGap * static_cast<float>(kRanges - 1)) / static_cast<float>(kRanges);
    return {static_cast<float>(index) * (w + kCardGap), 0.0f, w, area().h};
}

int RangeChoice::cardAt(float x) const noexcept {
    for (int i = 0; i < static_cast<int>(kRanges); ++i)
        if (const RectF r = card(i); x >= r.x && x < r.x + r.w) return i;
    return -1;
}

void RangeChoice::choose(int index) {
    if (index < 0 || index == index_ || !ranges_[static_cast<std::size_t>(index)].exists()) return;
    setIndex(index);
    fire(onChange, index);
}

std::string RangeChoice::describe() const {
    const std::string what = ui.tr("What is exported", "导出哪一段");
    if (over_ < 0) return what;
    const ExportRange& r = ranges_[static_cast<std::size_t>(over_)];
    return r.name.in(ui) + " · " + (r.exists() ? r.text : r.missing.in(ui));
}

void RangeChoice::mouseMove(const juce::MouseEvent& e) {
    over_ = cardAt(mouseX(e));
    requestFrame();
}

void RangeChoice::mouseExit(const juce::MouseEvent& e) {
    over_ = -1;
    Control::mouseExit(e);
}

void RangeChoice::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    choose(cardAt(mouseX(e)));
}

void RangeChoice::mouseUp(const juce::MouseEvent&) { requestFrame(); }

bool RangeChoice::keyPressed(const juce::KeyPress& key) {
    const int step = key.isKeyCode(juce::KeyPress::rightKey) ? 1 : key.isKeyCode(juce::KeyPress::leftKey) ? -1 : 0;
    if (step == 0) return Control::keyPressed(key);
    for (int i = index_ + step; i >= 0 && i < static_cast<int>(kRanges); i += step)
        if (ranges_[static_cast<std::size_t>(i)].exists()) {
            choose(i);
            break;
        }
    return true;
}

void RangeChoice::tick(double dt) {
    Control::tick(dt);
    for (int i = 0; i < static_cast<int>(kRanges); ++i) {
        const auto n = static_cast<std::size_t>(i);
        lit_[n].set(i == index_ ? 1.0f : 0.0f);
        glow_[n].set(isHovered() && isEnabled() && i == over_ && ranges_[n].exists() ? 1.0f : 0.0f);
        animate(lit_[n], dt);
        animate(glow_[n], dt);
    }
}

void RangeChoice::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const Overdraw room(c, area());
    for (int i = 0; i < static_cast<int>(kRanges); ++i) {
        const auto n = static_cast<std::size_t>(i);
        const ExportRange& range = ranges_[n];
        const RectF r = card(i);
        const float radius = paint::radius(t, r.h), lit = std::clamp(lit_[n].value(), 0.0f, 1.0f);
        if (!range.exists()) {
            c.outline(r, t.lineSoft, radius);
        } else {
            paint::raised(c, t, r, t.raised.mix(t.raisedHover, glow_[n]).mix(t.accent, 0.16f * lit), radius, glow_[n]);
            c.outline(r, t.accent.fade(lit), radius, 1.5f);
        }
        if (i == index_) drawFocus(c, r, radius);
        // The dot of a radio button, so that it is clear that one of them always counts.
        const float cx = r.x + 17.0f, cy = r.cy();
        const Color ring = range.exists() ? t.textFaint.mix(t.accent, lit) : t.line;
        c.circle(cx, cy, 5.0f, t.inset, ring, 1.5f);
        if (lit > 0.01f && range.exists()) c.circle(cx, cy, 2.6f * lit, t.accent);
        const float x = r.x + 31.0f, w = r.w - 37.0f;
        const Color ink = range.exists() ? t.text.mix(t.textDim, 0.35f * (1.0f - std::max(lit, glow_[n].value()))) : t.textFaint;
        c.textIn(fonts::strong, {x, r.y + 5.0f, w, 16.0f}, range.name.in(ui), ink);
        c.textIn(fonts::small, {x, r.y + 21.0f, w, 14.0f}, range.exists() ? range.text : range.missing.in(ui), range.exists() ? t.textDim : t.textFaint);
    }
}

// ----------------------------------------------------------------------------------------- picture
void ExportPicture::setRange(Tick start, Tick end, double tailSeconds) {
    if (start_ == start && end_ == end && tail_ == tailSeconds) return;
    start_ = start;
    end_ = end;
    tail_ = tailSeconds;
    stale_ = true;
    requestFrame();
}

void ExportPicture::setNotesOnly(bool notesOnly) {
    if (notesOnly_ == notesOnly) return;
    notesOnly_ = notesOnly;
    stale_ = true;
    requestFrame();
}

void ExportPicture::showProgress(float progress) {
    if (show_ != Show::progress) progress_.snap(0.0f);
    show_ = Show::progress;
    progress_.set(progress);
    requestFrame();
}

void ExportPicture::showWaveform(std::vector<float> picture) {
    waveform_ = std::move(picture);
    show_ = Show::waveform;
    grow_.restart();
    requestFrame();
}

void ExportPicture::showSong() {
    if (show_ == Show::song) return;
    show_ = Show::song;
    waveform_.clear();
    requestFrame();
}

void ExportPicture::readSong() {
    const Project& p = ui.project();
    const TempoMap map(p);
    const Tick content = std::max<Tick>(p.contentEnd(), end_);
    seconds_ = std::max(1.0, map.ticksToSeconds(static_cast<double>(content)) + tail_ * 0.35);
    const auto place = [&](Tick at) { return static_cast<float>(map.ticksToSeconds(static_cast<double>(at)) / seconds_); };
    blocks_.clear();
    dots_.clear();
    rows_ = 0;
    const bool solo = p.anySolo();
    for (const auto& track : p.tracks) {
        if (track->clips.empty()) continue;
        const bool silent = track->mute || (!notesOnly_ && solo && !track->solo);       // a MIDI file has no solo
        for (const auto& clip : track->clips) {
            const float x = place(clip->start);
            const int color = clip->color >= 0 ? clip->color : track->color;
            blocks_.push_back({x, place(clip->end()) - x, rows_, color, clip->type == ClipType::audio, silent || clip->muted});
            if (!notesOnly_ || dots_.size() >= kMostDots) continue;
            int low = 127, high = 0;
            for (const Note& n : clip->midi->notes) {
                low = std::min<int>(low, n.pitch);
                high = std::max<int>(high, n.pitch);
            }
            visitClipNotes(*clip, [&](const Note& n, Tick start, Tick length) {
                if (n.muted || dots_.size() >= kMostDots) return;
                const float from = place(start);
                dots_.push_back({from, place(start + length) - from, high > low ? static_cast<float>(n.pitch - low) / static_cast<float>(high - low) : 0.5f, rows_, color, silent || clip->muted});
            });
        }
        ++rows_;
    }
    from_.set(place(start_));
    to_.set(place(end_));
    ring_.set(static_cast<float>(tail_ * 0.35 / seconds_));
}

void ExportPicture::tick(double dt) {
    if (stale_ || revision_ != ui.doc().revision()) {
        stale_ = false;
        revision_ = ui.doc().revision();
        readSong();
        if (!std::exchange(placed_, true)) {
            from_.snap(from_.target());
            to_.snap(to_.target());
            ring_.snap(ring_.target());
        }
        requestFrame();
    }
    for (Spring* s : {&from_, &to_, &ring_, &progress_}) {
        if (ui.reducedMotion) s->snap(s->target());
        else if (s->step(dt)) requestFrame();
    }
    if (ui.reducedMotion) grow_.finish();
    else if (grow_.step(dt)) requestFrame();
}

void ExportPicture::draw(Canvas& c) {
    const Theme& t = theme();
    const float radius = t.controlRadius + 1.0f;
    c.box(area(), {.fill = paint::screen(t), .radius = radius, .border = t.line});
    const RectF r = area().inset(9.0f, 8.0f);
    const gfx::ScopedClip clip(c, area().inset(1.0f));
    if (show_ == Show::waveform) drawWaveform(c, r);
    else drawSong(c, r);
}

void ExportPicture::drawSong(Canvas& c, RectF r) {
    const Theme& t = theme();
    if (rows_ == 0) {
        c.textIn(fonts::small, r, ui.tr("The song has no clips yet", "歌曲里还没有片段"), paint::screenInk(t), Align::center);
        return;
    }
    const float pitch = std::clamp(r.h / static_cast<float>(rows_), 1.0f, notesOnly_ ? 30.0f : 9.0f), height = std::max(c.hairline(), pitch - (pitch >= 4.0f ? 2.0f : pitch >= 2.0f ? 1.0f : 0.0f));
    const float top = r.y + (r.h - pitch * static_cast<float>(rows_)) * 0.5f, radius = std::min(notesOnly_ ? 3.0f : 1.5f, height * 0.4f);
    const bool showsNotes = notesOnly_ && height >= 7.0f;
    for (const Block& b : blocks_) {
        const bool out = b.silent || (notesOnly_ && b.audio);
        const Color color = t.track(b.color).base.fade(out ? 0.16f : showsNotes ? 0.26f : 1.0f);
        c.box({r.x + b.x * r.w, top + static_cast<float>(b.row) * pitch, std::max(1.0f, b.w * r.w - 1.0f), height}, color, radius);
    }
    if (showsNotes) {
        const float thick = std::clamp(height / 9.0f, 1.0f, 2.0f), room = height - 4.0f - thick;
        for (const Dot& d : dots_) c.rect({r.x + d.x * r.w, top + static_cast<float>(d.row) * pitch + 2.0f + (1.0f - d.y) * room, std::max(1.0f, d.w * r.w - 0.5f), thick}, t.track(d.color).base.fade(d.silent ? 0.25f : 1.0f));
    }

    // Everything that is not exported sinks into the background.
    const float x0 = r.x + from_ * r.w, x1 = r.x + to_ * r.w, x2 = std::min(r.x + r.w, x1 + ring_ * r.w);
    const RectF all = area();
    const Color veil = paint::screen(t).withAlpha(0.74f);
    c.rect({0.0f, 0.0f, std::max(0.0f, x0 - 1.0f), all.h}, veil);
    c.rect({x2 + 1.0f, 0.0f, std::max(0.0f, all.w - x2 - 1.0f), all.h}, veil);
    if (ring_ > 0.0f) c.gradient({x1, 1.0f, x2 - x1, all.h - 2.0f}, t.accent.fade(0.22f), t.accent.fade(0.0f), true);

    if (show_ == Show::progress) {
        const RectF part{x0, 1.0f, x2 - x0, all.h - 2.0f};
        const float at = part.x + part.w * progress_;
        c.wipe(part, progress_, paint::screen(t).withAlpha(0.66f));
        c.rect({at - 0.75f, 1.0f, 1.5f, all.h - 2.0f}, t.play);
        c.glow({at - 1.0f, 1.0f, 2.0f, all.h - 2.0f}, 1.0f, 7.0f, t.play.fade(0.5f * t.glow));
        return;
    }
    // A bracket holds the exported part.
    for (const float x : {x0 - 1.5f, x1 + 0.5f}) c.rect({x, 0.0f, 1.0f, all.h}, t.accent);
    const float cap = 5.0f;
    for (const float y : {0.0f, all.h - 1.5f}) {
        c.rect({x0 - 1.5f, y, cap, 1.5f}, t.accent);
        c.rect({x1 + 1.5f - cap, y, cap, 1.5f}, t.accent);
    }
}

void ExportPicture::drawWaveform(Canvas& c, RectF r) const {
    const Theme& t = theme();
    const float pitch = 3.0f, middle = r.cy();
    const int bars = std::max(1, static_cast<int>(r.w / pitch));
    const std::size_t columns = waveform_.size();
    if (columns == 0) return;
    const float limit = std::pow(10.0f, -0.05f);                // -1 dB
    for (int i = 0; i < bars; ++i) {
        const std::size_t from = columns * static_cast<std::size_t>(i) / static_cast<std::size_t>(bars), to = std::max(from + 1, columns * static_cast<std::size_t>(i + 1) / static_cast<std::size_t>(bars));
        float level = 0.0f;
        for (std::size_t k = from; k < std::min(to, columns); ++k) level = std::max(level, waveform_[k]);
        // They rise one after the other, from left to right.
        const float place = static_cast<float>(i) / static_cast<float>(bars), up = std::clamp(grow_.linear() * 1.7f - place * 0.7f, 0.0f, 1.0f);
        const float height = std::max(1.0f, std::min(1.0f, level) * r.h * (1.0f - (1.0f - up) * (1.0f - up)));
        const Color color = level > 1.0f ? t.danger : level > limit ? t.warn : t.play;
        c.box({r.x + static_cast<float>(i) * pitch, middle - height * 0.5f, pitch - 1.0f, height}, color, 1.0f);
    }
}

// -------------------------------------------------------------------------------------------- note
void ExportNote::set(std::vector<std::string> lines, std::string icon, Tint tint) {
    tint_ = tint;
    if (lines_ == lines && icon_ == icon) return;
    lines_ = std::move(lines);
    icon_ = std::move(icon);
    tooltip.clear();
    for (const auto& line : lines_) tooltip += (tooltip.empty() ? "" : "\n") + line;
    wrapped_ = false;
    requestFrame();
}

void ExportNote::draw(Canvas& c) {
    if (lines_.empty()) return;
    const Theme& t = theme();
    const float line = 15.0f, left = icon_.empty() ? 0.0f : 20.0f;
    const auto most = static_cast<std::size_t>(std::max(1.0f, area().h / line));
    if (!wrapped_) {
        wrapped_ = true;
        rows_.clear();
        for (const auto& text : lines_)
            for (auto& row : ui.gfx.text.wrap(fonts::small, text, area().w - left)) rows_.push_back(std::move(row));
        if (rows_.size() > most) {
            rows_.resize(most);
            rows_.back() = ui.gfx.text.elide(fonts::small, rows_.back() + " …", area().w - left - 4.0f);
        }
    }
    const float top = std::max(0.0f, (area().h - line * static_cast<float>(rows_.size())) * 0.5f);
    if (!icon_.empty()) c.icon(icon_, 1.0f, top + 1.0f, 13.0f, tint_.in(t));
    for (std::size_t i = 0; i < rows_.size(); ++i) c.textIn(fonts::small, {left, top + line * static_cast<float>(i), area().w - left + 2.0f, line}, rows_[i], t.textDim);
}

// ------------------------------------------------------------------------------------------- strip
ExportStrip::ExportStrip(UiContext& context) : View(context), main(context, {}, {}, Button::Look::primary), again(context, {"Again", "再来一次"}, "arrow-counter-clockwise", Button::Look::flat), bar_(context, &Theme::play) {
    id = "export.status";
    main.id = "export.start";
    again.id = "export.again";
    bar_.id = "export.progress";
    addAndMakeVisible(main);
    addChildComponent(again);
    addChildComponent(bar_);
}

void ExportStrip::show(State state, std::string title, std::string detail) {
    if (state_ == state && title_ == title && detail_ == detail) return;
    if (state_ != state) {
        swap_.restart();
        if (state == State::done) {
            check_.snap(0.3f);
            check_.set(1.0f);
        }
    }
    state_ = state;
    title_ = std::move(title);
    detail_ = std::move(detail);
    bar_.setVisible(state == State::running);
    again.setVisible(state == State::done);                     // after a failure the main button tries again
    resized();
    requestFrame();
}

void ExportStrip::setProgress(float progress) { bar_.setValue(progress); }

void ExportStrip::resized() {
    const int h = getHeight(), buttonHeight = 30, pad = 12;
    const int width = std::max(104, main.idealWidth());
    main.setBounds(getWidth() - pad - width, (h - buttonHeight) / 2, width, buttonHeight);
    const int second = again.idealWidth();
    again.setBounds(main.getX() - 6 - second, main.getY(), second, buttonHeight);
    bar_.setBounds(44, h - 21, std::max(10, main.getX() - 44 - 18), 10);
}

void ExportStrip::tick(double dt) {
    if (ui.reducedMotion) {
        swap_.finish();
        check_.snap(check_.target());
    }
    const bool moves = swap_.step(dt), hops = check_.step(dt);
    if (moves || hops) requestFrame();
}

void ExportStrip::draw(Canvas& c) {
    const Theme& t = theme();
    const float radius = t.panelRadius;
    c.box(area(), {.fill = t.inset, .radius = radius, .border = t.line});
    const Color tint = state_ == State::done ? t.good : state_ == State::failed ? t.danger : state_ == State::running ? t.play : t.textDim;
    if (state_ == State::done || state_ == State::failed) c.box(area().inset(1.0f), tint.fade(0.08f), radius - 1.0f);
    const char* const icon = state_ == State::done ? "check-circle.fill" : state_ == State::failed ? "warning.fill" : state_ == State::running ? "waveform" : "export";
    const float size = 20.0f * (state_ == State::done ? check_.value() : 1.0f);
    c.iconIn(icon, {12.0f, 0.0f, 22.0f, area().h}, size, tint);

    // The new text comes up from below.
    const float shift = (1.0f - swap_.easeOut()) * 5.0f;
    const gfx::ScopedAlpha appear(c, 0.2f + 0.8f * swap_.easeOut());
    const float right = again.isVisible() ? static_cast<float>(again.getX()) : static_cast<float>(main.getX()), w = right - 44.0f - 10.0f;
    c.textIn(fonts::strong, {44.0f, area().cy() - 18.0f + shift, w, 18.0f}, title_, t.text);
    if (state_ != State::running) c.textIn(fonts::small, {44.0f, area().cy() + 1.0f + shift, w, 15.0f}, detail_, t.textDim);
    else c.textIn(fonts::small, {44.0f, area().cy() - 18.0f + shift, w, 18.0f}, detail_, t.textDim, Align::right);
}

}  // namespace bitlody::ui::topbar
