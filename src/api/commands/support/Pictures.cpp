#include "api/commands/support/Pictures.h"

#include "core/Edit.h"
#include "core/Music.h"
#include "gfx/SoftRenderer.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace bitlody::cmd {

namespace {

using gfx::Canvas;
using gfx::Color;
using gfx::RectF;

constexpr int kPatch = 28;
constexpr int kWidth = 40 * kPatch;
constexpr gfx::Font kLabel{gfx::Face::regular, 14.0f}, kStrong{gfx::Face::bold, 14.0f}, kTitle{gfx::Face::bold, 17.0f};
constexpr float kHeader = 32.0f, kAxisHeight = 22.0f, kMargin = 12.0f;

// The colours of the theme "slate", so that a picture shown to the user looks like the program.
constexpr Color kPanel = Color::hex(0x333f48), kInset = Color::hex(0x2a343c), kText = Color::hex(0xe6edf1), kTextDim = Color::hex(0xafbdc6), kTextFaint = Color::hex(0x7b8d98), kInk = Color::hex(0x1f282e);
constexpr Color kBarLine = Color::hex(0x1c2429), kBeatLine = Color::hex(0x29343c), kAccent = Color::hex(0xffb36b), kDanger = Color::hex(0xf08080);
constexpr Color kRowInScale = Color::hex(0x34414a), kRowRoot = Color::hex(0x3f4f5a), kRowOutside = Color::hex(0x29333b);
constexpr std::array<Color, 16> kPalette = {Color::hex(0xe99a8b), Color::hex(0xeab27d), Color::hex(0xe4cd80), Color::hex(0xbdd487), Color::hex(0x95d19b), Color::hex(0x80cdb7), Color::hex(0x7dc6da), Color::hex(0x88b4e7),
                                            Color::hex(0x9da5eb), Color::hex(0xb89ce7), Color::hex(0xd699d9), Color::hex(0xe798b9), Color::hex(0xd98d98), Color::hex(0xbba590), Color::hex(0xa0b3be), Color::hex(0xc8d4db)};
Color trackColor(int index) { return kPalette[static_cast<std::size_t>(std::clamp(index, 0, 15))]; }

// Loudness as one hue from dark to light.
Color heat(double amount) {
    static constexpr std::array<Color, 6> kSteps = {Color::hex(0x20292f), Color::hex(0x2b4c5b), Color::hex(0x387890), Color::hex(0x5eabc4), Color::hex(0xa5dbe8), Color::hex(0xf3fcfe)};
    const double at = std::clamp(amount, 0.0, 1.0) * (static_cast<double>(kSteps.size()) - 1.0);
    const auto i = std::min(static_cast<std::size_t>(at), kSteps.size() - 2);
    return kSteps[i].mix(kSteps[i + 1], static_cast<float>(at - static_cast<double>(i)));
}

// A picture in the making. Physical pixels and units are the same here.
class Sheet {
public:
    Sheet(gfx::Resources& resources, float height) : resources_(resources), list_(blank(height)), canvas(list_, resources) {}
    gfx::Image image() const { return gfx::renderToImage(list_, resources_.atlas); }
    void title(const std::string& text, float right = kWidth - kMargin) { canvas.textIn(kTitle, {kMargin, 0, right - kMargin, kHeader}, text, kText); }

private:
    static gfx::DrawList blank(float height) {
        gfx::DrawList list;
        const int patches = (static_cast<int>(std::ceil(height)) + kPatch - 1) / kPatch;
        list.reset(kWidth, patches * kPatch, 1.0f, kPanel);
        return list;
    }
    gfx::Resources& resources_;
    gfx::DrawList list_;

public:
    Canvas canvas;          // draws into list_
};

// Turns song positions into x coordinates.
class Columns {
public:
    Columns(const TimeAxis& axis, RectF plot, bool bySeconds = false) : axis_(axis), plot_(plot), bySeconds_(bySeconds), from_(at(axis.range.start)), to_(std::max(at(axis.range.end), from_ + 1.0e-6)) {}
    float x(Tick t) const { return plot_.x + static_cast<float>((at(t) - from_) / (to_ - from_)) * plot_.w; }
    float clampedX(Tick t) const { return std::clamp(x(t), plot_.x, plot_.right()); }

    // Bar numbers above the plot and lines through it, only as many as there is room for.
    void draw(Canvas& c, Color line, float lineTop) const {
        const auto& map = axis_.time.map();
        const int first = map.barIndexAt(axis_.range.start), last = map.barIndexAt(axis_.range.end - 1);
        const float barWidth = plot_.w / static_cast<float>(last - first + 1);
        int step = 1;
        while (static_cast<float>(step) * barWidth < 44.0f) step *= 2;
        const int lineStep = barWidth >= 6.0f ? 1 : step;
        for (int bar = first; bar <= last; ++bar) {
            const Tick start = map.barStart(bar);
            if (start < axis_.range.start) continue;
            if (bar % lineStep == 0) c.rect({x(start), lineTop, 1, plot_.bottom() - lineTop}, line);
            if (bar % step == 0) c.text(kLabel, x(start) + 3, plot_.y - 7, std::to_string(bar + 1), kTextDim);
        }
    }
    void drawBeats(Canvas& c, Color line) const {
        const auto& map = axis_.time.map();
        Tick t = map.barStart(map.barIndexAt(axis_.range.start));
        const auto beatAt = [&](Tick at) { return kTicksPerBeat * 4 / map.meterAt(at).den; };
        if (static_cast<float>(ticksToBeats(axis_.range.length())) * 9.0f > plot_.w) return;       // too dense to be told apart
        for (; t < axis_.range.end; t += beatAt(t))
            if (t > axis_.range.start) c.rect({x(t), plot_.y, 1, plot_.h}, line);
    }

private:
    double at(Tick t) const { return bySeconds_ ? axis_.time.map().ticksToSeconds(static_cast<double>(t)) : static_cast<double>(t); }
    const TimeAxis& axis_;
    RectF plot_;
    bool bySeconds_;
    double from_, to_;
};

// Swatches with names, from the right edge to the left. Returns where they begin.
float drawLegend(Canvas& c, const std::vector<RollPicture::Part>& parts) {
    float x = kWidth - kMargin;
    for (auto p = parts.rbegin(); p != parts.rend(); ++p) {
        const float w = c.measure(kLabel, p->name);
        if (x - w - 40 < kWidth * 0.4f) break;
        x -= w;
        c.text(kLabel, x, 21, p->name, kTextDim);
        x -= 17;
        c.box({x, 10, 12, 12}, trackColor(p->color), 3);
        x -= 14;
    }
    return x;
}

}  // namespace

// -------------------------------------------------------------------------------------- piano roll
gfx::Image drawRoll(gfx::Resources& resources, const TimeAxis& axis, const RollPicture& picture) {
    Sheet sheet(resources, 20 * kPatch);
    Canvas& c = sheet.canvas;
    const bool drums = !picture.rows.empty(), several = picture.parts.size() > 1;
    sheet.title(picture.title, several ? drawLegend(c, picture.parts) : kWidth - kMargin);

    // Rows: the sounds of a drum kit, or the keys that are used with a little air around them.
    std::vector<std::pair<int, std::string>> rows = picture.rows;
    if (!drums) {
        int low = 127, high = 0;
        for (const auto& part : picture.parts)
            for (const auto& n : part.notes) {
                low = std::min(low, n.pitch);
                high = std::max(high, n.pitch);
            }
        if (low > high) low = high = 60;
        low = std::max(0, low - 2);
        high = std::min(127, high + 2);
        for (bool below = true; high - low < 15; below = !below) (below ? low : high) += below ? (low > 0 ? -1 : 1) : (high < 127 ? 1 : -1);
        for (int pitch = low; pitch <= high; ++pitch) rows.emplace_back(pitch, noteName(pitch, picture.flats));
    }
    float gutter = 40;
    for (const auto& r : rows) gutter = std::max(gutter, std::min(150.0f, c.measure(kLabel, r.second) + 8));
    const float velocityHeight = several ? 0.0f : 64.0f;
    const RectF plot{kMargin + gutter, kHeader + kAxisHeight, kWidth - 2 * kMargin - gutter, 20 * kPatch - kHeader - kAxisHeight - velocityHeight - kMargin};
    const float rowHeight = plot.h / static_cast<float>(rows.size());
    const auto rowTop = [&](std::size_t i) { return plot.bottom() - static_cast<float>(i + 1) * rowHeight; };
    const Columns columns(axis, plot);

    for (std::size_t i = 0; i < rows.size(); ++i) {
        const int pitch = rows[i].first;
        const bool root = !drums && floorMod(pitch, 12) == picture.key.root;
        const Color fill = drums ? (i % 2 == 0 ? kRowInScale : kInset) : root ? kRowRoot : inScale(pitch, picture.key.root, picture.key.scale) ? kRowInScale : kRowOutside;
        c.rect({plot.x, rowTop(i), plot.w, rowHeight + 1}, fill);
    }
    columns.drawBeats(c, kBeatLine);
    columns.draw(c, kBarLine, plot.y - 4);

    // Row names: every one where there is room, otherwise C and the root first.
    std::vector<float> taken;
    for (int round = 0; round < 3; ++round)
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const int pitchClass = static_cast<int>(floorMod(rows[i].first, 12));
            const bool scale = drums || inScale(rows[i].first, picture.key.root, picture.key.scale), important = drums || pitchClass == picture.key.root;
            if (!drums && (round == 0 ? pitchClass != 0 : round == 1 ? !important : !scale && rowHeight < 14)) continue;
            const float y = rowTop(i) + rowHeight / 2;
            if (std::any_of(taken.begin(), taken.end(), [&](float other) { return std::abs(other - y) < 13.5f; })) continue;
            taken.push_back(y);
            c.textIn(important && !drums ? kStrong : kLabel, {kMargin, y - 9, gutter - 6, 18}, rows[i].second, important ? kText : scale ? kTextDim : kTextFaint, gfx::Align::right);
        }

    const Tick step = kTicks16th;
    for (const auto& part : picture.parts)
        for (const auto& n : part.notes) {
            const auto row = std::find_if(rows.begin(), rows.end(), [&](const auto& r) { return r.first == n.pitch; });
            if (row == rows.end() || n.start >= axis.range.end || n.start + n.length <= axis.range.start) continue;
            const float x0 = columns.clampedX(n.start), x1 = columns.clampedX(n.start + (drums ? std::min(n.length, step) : n.length));
            const RectF r{x0, rowTop(static_cast<std::size_t>(row - rows.begin())) + 1, std::max(3.0f, x1 - x0 - 1), std::max(2.0f, rowHeight - 1)};
            const Color full = trackColor(part.color);
            if (n.muted) {
                c.outline(r, full.fade(0.6f), 2);
                continue;
            }
            gfx::BoxStyle style;
            style.fill = kInset.mix(full, 0.35f + 0.65f * static_cast<float>(n.velocity) / 127.0f);
            style.radius = 2.5f;
            if (several) style.border = kInk;           // notes of different tracks may cover each other
            c.box(r, style);
            if (!drums && rowHeight >= 15 && r.w >= c.measure(kLabel, row->second) + 8) c.text(kLabel, r.x + 4, r.cy() + 5, row->second, kInk);
        }

    if (!several && !picture.parts.empty()) {
        const RectF lane{plot.x, plot.bottom() + 6, plot.w, velocityHeight - 6};
        c.rect(lane, kInset);
        c.textIn(kLabel, {kMargin, lane.y + 8, gutter - 6, 18}, "vel", kTextDim, gfx::Align::right);
        for (const auto& n : picture.parts.front().notes) {
            if (n.muted || n.start < axis.range.start || n.start >= axis.range.end) continue;
            const float h = lane.h * static_cast<float>(n.velocity) / 127.0f;
            c.box({columns.x(n.start), lane.bottom() - h, 3, h}, trackColor(picture.parts.front().color), 1);
        }
    }
    return sheet.image();
}

// ------------------------------------------------------------------------------------- arrangement
gfx::Image drawArrangement(gfx::Resources& resources, const TimeAxis& axis, const ArrangementPicture& picture) {
    const std::size_t count = std::min(picture.rows.size(), kMostRows);
    const float rowHeight = count <= 8 ? 56.0f : count <= 14 ? 42.0f : 28.0f;
    const float sectionHeight = picture.sections.empty() ? 0.0f : 26.0f;
    const float top = kHeader + sectionHeight + kAxisHeight;
    Sheet sheet(resources, top + static_cast<float>(std::max<std::size_t>(count, 1)) * rowHeight + kMargin);
    Canvas& c = sheet.canvas;
    sheet.title(picture.title);

    float gutter = 90;
    for (std::size_t i = 0; i < count; ++i) gutter = std::max(gutter, std::min(200.0f, c.measure(kStrong, picture.rows[i].name) + 26 + 12 * static_cast<float>(picture.rows[i].depth)));
    const RectF plot{kMargin + gutter, top, kWidth - 2 * kMargin - gutter, static_cast<float>(count) * rowHeight};
    const Columns columns(axis, plot);

    for (const auto& s : picture.sections) {
        if (s.start >= axis.range.end || s.end <= axis.range.start) continue;
        const float x0 = columns.clampedX(s.start), x1 = columns.clampedX(s.end);
        const RectF r{x0, kHeader, x1 - x0 - 2, 20};
        c.box(r, Color::hex(0x4a5a66), 4);
        c.textIn(kStrong, r.inset(6, 0), s.name, kText);
    }
    for (std::size_t i = 0; i < count; ++i) c.rect({plot.x, plot.y + static_cast<float>(i) * rowHeight, plot.w, rowHeight - 1}, kInset);
    columns.draw(c, kBarLine, plot.y - 4);

    for (std::size_t i = 0; i < count; ++i) {
        const auto& row = picture.rows[i];
        const float y = plot.y + static_cast<float>(i) * rowHeight, indent = 12 * static_cast<float>(row.depth);
        c.box({kMargin + indent, y + 4, 5, rowHeight - 9}, trackColor(row.color), 2);
        c.textIn(kStrong, {kMargin + indent + 12, y, gutter - indent - 18, rowHeight - 1}, row.name, row.muted ? kTextFaint : kText);
        for (const auto& b : row.blocks) {
            if (b.start >= axis.range.end || b.end <= axis.range.start) continue;
            const float x0 = columns.clampedX(b.start), x1 = columns.clampedX(b.end);
            const RectF r{x0, y + 1, std::max(2.0f, x1 - x0 - 2), rowHeight - 3};
            const Color base = trackColor(b.color);
            const gfx::ScopedAlpha dim(c, b.muted || row.muted ? 0.4f : 1.0f);
            const gfx::ScopedClip inside(c, r);
            c.box(r, kPanel.mix(base, 0.45f), 4);
            const bool named = rowHeight >= 40 && !b.name.empty() && r.w > 24;
            if (named) c.textIn(kLabel, {r.x + 5, r.y + 1, r.w - 8, 17}, b.name, kText);
            const RectF body{r.x, r.y + (named ? 19.0f : 3.0f), r.w, r.h - (named ? 22.0f : 6.0f)};
            if (b.audio) c.rect({body.x + 3, body.cy(), body.w - 6, 2}, base.lighter(0.3f));      // audio: a line
            int low = 127, high = 0;
            for (const auto& n : b.notes) {
                low = std::min(low, n.pitch);
                high = std::max(high, n.pitch);
            }
            const float span = static_cast<float>(std::max(high - low, 6));
            for (const auto& n : b.notes) {
                if (n.start >= axis.range.end || n.start + n.length <= axis.range.start) continue;
                const float nx = columns.clampedX(n.start), ny = body.bottom() - 2 - (body.h - 2) * static_cast<float>(n.pitch - low) / span;
                c.rect({nx, ny, std::max(1.5f, columns.clampedX(n.start + n.length) - nx - 0.5f), 2}, base.lighter(n.muted ? 0.0f : 0.35f));
            }
            for (const Tick t : b.repeats)
                if (t > axis.range.start && t < axis.range.end) c.rect({columns.x(t), r.y, 1, 6}, kText);
        }
    }
    if (picture.rows.empty()) c.text(kLabel, kMargin, top + 20, "no tracks", kTextDim);
    return sheet.image();
}

// ------------------------------------------------------------------------------------- spectrogram
namespace {
constexpr int kCell = 2;
constexpr double kLowHz = 30.0, kHighHz = 18000.0;
constexpr double kQuietDb = -84.0, kLoudDb = -12.0;     // the ends of the colour scale
}  // namespace

dsp::SpectrogramOptions spectrogramOptions() {
    dsp::SpectrogramOptions o;
    o.columns = kSpectrogramColumns / kCell;
    o.rows = kSpectrogramRows / kCell;
    o.lowHz = kLowHz;
    o.highHz = kHighHz;
    return o;
}

gfx::Image drawSpectrogram(gfx::Resources& resources, const TimeAxis& axis, const std::string& title, const dsp::Spectrogram& s) {
    Sheet sheet(resources, 16 * kPatch);
    Canvas& c = sheet.canvas;
    sheet.title(title);
    const RectF plot{60, kHeader + kAxisHeight, kSpectrogramColumns, kSpectrogramRows};
    const Columns columns(axis, plot, true);
    const auto yOf = [&](double hz) { return plot.bottom() - static_cast<float>(std::log(hz / kLowHz) / std::log(kHighHz / kLowHz)) * plot.h; };

    columns.draw(c, kTextFaint, plot.y - 4);
    for (const auto& [hz, name] : std::initializer_list<std::pair<double, const char*>>{{50, "50"}, {100, "100"}, {200, "200"}, {500, "500"}, {1000, "1k"}, {2000, "2k"}, {5000, "5k"}, {10000, "10k"}}) {
        c.rect({plot.x - 5, yOf(hz), 5, 1}, kTextDim);
        c.text(kLabel, plot.x - 9, yOf(hz) + 5, name, kTextDim, gfx::Align::right);
    }
    c.text(kLabel, plot.x - 9, plot.y - 7, "Hz", kTextFaint, gfx::Align::right);
    // Clock time below, for everything that is no music.
    const double seconds = std::max(s.seconds, 0.001), stepSeconds = seconds > 240 ? 60 : seconds > 80 ? 20 : seconds > 24 ? 5 : seconds > 8 ? 2 : 1;
    const double begins = axis.time.map().ticksToSeconds(static_cast<double>(axis.range.start));
    for (double t = 0; t < seconds; t += stepSeconds) c.text(kLabel, plot.x + static_cast<float>(t / seconds) * plot.w, plot.bottom() + 18, clockText(begins + t), kTextFaint);
    // The scale
    const RectF scale{plot.right() + 14, plot.y, 14, plot.h};
    for (int y = 0; y < kSpectrogramRows; y += 4) c.rect({scale.x, scale.y + static_cast<float>(y), scale.w, 4}, heat(1.0 - static_cast<double>(y) / kSpectrogramRows));
    for (double db = kLoudDb; db >= kQuietDb; db -= 12.0) c.text(kLabel, scale.right() + 5, scale.y + scale.h * static_cast<float>((kLoudDb - db) / (kLoudDb - kQuietDb)) + 5, numberText(db), kTextDim);
    c.text(kLabel, scale.x, scale.y - 7, "dB", kTextFaint);

    gfx::Image image = sheet.image();
    // The map itself goes straight into the pixels; bar lines shine through.
    for (int column = 0; column < s.columns; ++column)
        for (int row = 0; row < s.rows; ++row) {
            const Color color = heat((static_cast<double>(s.at(column, row)) - kQuietDb) / (kLoudDb - kQuietDb));
            for (int dx = 0; dx < kCell; ++dx)
                for (int dy = 0; dy < kCell; ++dy) {
                    const int x = static_cast<int>(plot.x) + column * kCell + dx, y = static_cast<int>(plot.bottom()) - 1 - row * kCell - dy;
                    const bool line = image.at(x, y) == kTextFaint.packed();
                    image.at(x, y) = (line ? color.mix(kText, 0.3f) : color).packed();
                }
        }
    return image;
}

// ----------------------------------------------------------------------------------------- balance
gfx::Image drawBalance(gfx::Resources& resources, const BalancePicture& picture) {
    constexpr float kRow = 28.0f, kTop = 64.0f;
    constexpr double kFloor = -60.0;
    const std::size_t count = std::min(picture.rows.size(), kMostRows);
    Sheet sheet(resources, kTop + static_cast<float>(count) * kRow + kMargin);
    Canvas& c = sheet.canvas;
    sheet.title(picture.title);

    const RectF names{kMargin, kTop, 180, 0}, levels{204, kTop, 330, static_cast<float>(count) * kRow}, pans{650, kTop, 110, 0}, bands{784, kTop, 324, 0};
    const auto levelX = [&](double db) { return levels.x + levels.w * static_cast<float>((std::clamp(db, kFloor, 0.0) - kFloor) / -kFloor); };
    for (double db = kFloor; db <= 0.0; db += 12.0) {
        c.rect({levelX(db), levels.y - 4, 1, levels.h + 4}, kBeatLine);
        c.text(kLabel, levelX(db), kTop - 10, numberText(db), kTextFaint, gfx::Align::center);
    }
    c.text(kLabel, levels.right() + 14, kTop - 10, "LUFS / peak dB", kTextDim);
    c.text(kLabel, pans.x + 2, kTop - 26, "L", kTextDim);
    c.text(kLabel, pans.right() - 2, kTop - 26, "R", kTextDim, gfx::Align::right);
    c.text(kLabel, pans.cx(), kTop - 26, "pan", kTextDim, gfx::Align::center);
    const float cell = bands.w / static_cast<float>(dsp::kNumBands);
    static constexpr std::array<const char*, dsp::kNumBands> kShort = {"sub", "bass", "lo-mid", "mid", "hi-mid", "high", "air"};
    for (std::size_t b = 0; b < dsp::kNumBands; ++b) c.text(kLabel, bands.x + (static_cast<float>(b) + 0.5f) * cell, kTop - 10, kShort[b], kTextDim, gfx::Align::center);
    c.text(kLabel, bands.cx(), kTop - 26, "level per band, dB", kTextDim, gfx::Align::center);

    for (std::size_t i = 0; i < count; ++i) {
        const auto& row = picture.rows[i];
        const float y = kTop + static_cast<float>(i) * kRow;
        c.box({names.x, y + 7, 12, 12}, trackColor(row.color), 3);
        c.textIn(i == 0 ? kStrong : kLabel, {names.x + 18, y, names.w - 20, kRow - 2}, row.name, kText);
        if (row.lufs > kFloor) {
            gfx::BoxStyle bar;
            bar.fill = kAccent;
            bar.radius = 4;
            bar.corners = gfx::topRight | gfx::bottomRight;
            c.box({levels.x, y + 6, std::max(2.0f, levelX(row.lufs) - levels.x), 14}, bar);
        }
        if (row.peakDb > kFloor) c.rect({levelX(row.peakDb) - 1, y + 4, 2, 18}, row.peakDb > -1.0 ? kDanger : kText);
        const bool silent = row.lufs <= kSilenceDb;
        c.text(kLabel, levels.right() + 14, y + 18, silent ? "silent" : edit::numberText(row.lufs, 1) + " / " + edit::numberText(row.peakDb, 1), kText);
        if (silent) continue;
        c.rect({pans.x, y + 12, pans.w, 2}, kBeatLine);
        c.rect({pans.cx(), y + 8, 1, 10}, kTextFaint);
        c.circle(pans.cx() + static_cast<float>(std::clamp(row.pan, -1.0, 1.0)) * (pans.w / 2 - 5), y + 13, 5, kText);
        for (std::size_t b = 0; b < dsp::kNumBands; ++b) {
            const double amount = (row.bandDb[b] - kFloor) / -kFloor;
            const RectF r{bands.x + static_cast<float>(b) * cell + 1, y + 1, cell - 2, kRow - 3};
            c.box(r, heat(amount), 3);
            if (row.bandDb[b] > kFloor) c.textIn(kLabel, r, numberText(row.bandDb[b], 0), amount > 0.55 ? kInk : kText, gfx::Align::center);
        }
    }
    return sheet.image();
}

}  // namespace bitlody::cmd
