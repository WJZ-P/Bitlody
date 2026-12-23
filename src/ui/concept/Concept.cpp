// Visual reference for the look of Bitlody, drawn with the real canvas. Shows the main window with
// made-up content. Views are built to match it; this file is removed once they exist.
#include "dsp/Oscillator.h"
#include "ui/Panels.h"

#include <cmath>

namespace bitlody::ui {

namespace {

using gfx::BoxStyle;
using gfx::Point;
namespace fonts = gfx::fonts;

struct Concept final : View {
    explicit Concept(UiContext& c, int page) : View(c), page_(page) {}
    int page_;
    const Theme& t() const { return theme(); }

    // ---------------------------------------------------------------- building blocks
    void raised(Canvas& c, RectF r, bool on = false, Color tint = Color(0, 0, 0, 0), float radius = 5) {
        BoxStyle b;
        const Color base = tint.visible() ? tint : t().raised;
        b.fill = on ? base.lighter(0.06f) : t().raised.lighter(0.03f);
        b.fillBottom = on ? base.darker(0.06f) : t().raised.darker(0.05f);
        b.radius = radius;
        b.highlight = t().highlight;
        b.shadow = Color(10, 14, 18, 60);
        b.shadowBlur = 3;
        b.shadowY = 1;
        c.box(r, b);
    }
    void iconButton(Canvas& c, RectF r, const char* icon, bool on = false, Color tint = Color(0, 0, 0, 0), float size = 15) {
        raised(c, r, on, tint);
        c.iconIn(icon, r, size, on ? t().textOnAccent : t().textDim);
    }
    void flatIcon(Canvas& c, RectF r, const char* icon, bool on = false, float size = 15) {
        if (on) c.box(r, t().raised, 5);
        c.iconIn(icon, r, size, on ? t().accent : t().textDim);
    }
    void chip(Canvas& c, RectF r, const char* text, bool caret = true, const char* icon = nullptr) {
        c.box(r, t().inset, 5);
        RectF in = r.inset(8, 0);
        if (icon) { c.icon(icon, in.x, r.cy() - 6.5f, 13, t().textDim); in.cutLeft(18); }
        if (caret) { c.icon("caret-down", r.right() - 17, r.cy() - 5, 10, t().textFaint); in.cutRight(12); }
        c.textIn(fonts::small, in, text, t().text);
    }
    void knob(Canvas& c, float cx, float cy, float r, float value, Color col, bool bipolar = false) {
        const float a = -135 + 270 * value;
        c.ring(cx, cy, r, 2.6f, -135, 135, t().lcd);
        c.ring(cx, cy, r, 2.6f, bipolar ? 0 : -135, a, col);
        c.shadow({cx - r + 5, cy - r + 6.5f, 2 * r - 10, 2 * r - 10}, r - 5, 4, Color(8, 11, 14, 120));
        c.circle(cx, cy, r - 5, t().raised.lighter(0.16f), t().raised.darker(0.08f), t().line.withAlpha(0.35f), 1);
        const float k = a * 3.14159265f / 180.0f, dx = std::sin(k), dy = -std::cos(k);
        c.line(cx + dx * (r - 10), cy + dy * (r - 10), cx + dx * (r - 6.5f), cy + dy * (r - 6.5f), Color(255, 255, 255, 230), 2);
    }
    void led(Canvas& c, float x, float y, bool on, Color col) {
        if (on) c.glow({x - 1.5f, y - 1.5f, 3, 3}, 1.5f, 5, col.withAlpha(0.45f));
        c.circle(x, y, 3.6f, on ? col.lighter(0.15f) : t().inset, on ? Color(0, 0, 0, 0) : t().line, 1);
    }
    void meter(Canvas& c, RectF r, float level, float peak) {   // LED segments
        const float step = 3.5f;
        const int n = static_cast<int>(r.h / step);
        for (int i = 0; i < n; ++i) {
            const float v = (static_cast<float>(i) + 0.5f) / static_cast<float>(n);
            const Color on = v > 0.9f ? t().meterHigh : v > 0.74f ? t().meterMid : t().meterLow;
            const bool lit = v < level, top = std::abs(v - peak) < 0.5f / static_cast<float>(n);
            c.box({r.x, r.bottom() - static_cast<float>(i + 1) * step + 1, r.w, step - 1}, lit || top ? on : t().meterOff, 0.8f);
        }
    }
    void hmeter(Canvas& c, RectF r, float level) {
        const float step = 4;
        const int n = static_cast<int>(r.w / step);
        for (int i = 0; i < n; ++i) {
            const float v = (static_cast<float>(i) + 0.5f) / static_cast<float>(n);
            const Color on = v > 0.93f ? t().meterHigh : v > 0.8f ? t().meterMid : t().meterLow;
            c.box({r.x + static_cast<float>(i) * step, r.y, step - 1, r.h}, v < level ? on : t().meterOff, 0.8f);
        }
    }

    // ---------------------------------------------------------------- top bar
    void topBar(Canvas& c, float w) {
        c.gradient({0, 0, w, 56}, t().panel.lighter(0.05f), t().panel);
        c.rect({0, 55, w, 1}, t().line);
        // Menus above, hint line below, as in FL Studio.
        c.sprite("cat", 12, 7, 1.25f);
        float x = 44;
        for (const char* m : {"文件", "编辑", "添加", "视图", "工具", "帮助"}) x += c.text(fonts::body, x, 21, m, t().text) + 15;
        c.box({42, 30, 292, 19}, t().inset, 5);
        c.icon("info", 48, 33, 13, t().textFaint);
        c.textIn(fonts::small, {66, 30, 262, 19}, "拖动移动片段 · Alt 复制 · Shift 不吸附", t().textDim);

        // Transport
        x = 352;
        iconButton(c, {x, 13, 30, 30}, "stop.fill");
        const float px = x + 58, py = 28;
        c.shadow({px - 17, py - 15, 34, 34}, 17, 6, Color(8, 11, 14, 110));
        c.glow({px - 14, py - 14, 28, 28}, 14, 10, t().play.withAlpha(0.22f));
        c.circle(px, py, 18, t().play.lighter(0.18f), t().play.darker(0.06f), Color(0, 0, 0, 0), 0);
        c.icon("play.fill", px - 8, py - 9, 18, t().textOnAccent);
        const float rx = px + 44;
        c.shadow({rx - 14, py - 12, 28, 28}, 14, 5, Color(8, 11, 14, 100));
        c.circle(rx, py, 15, t().raised.lighter(0.08f), t().raised.darker(0.05f), Color(0, 0, 0, 0), 0);
        c.circle(rx, py, 6, t().record);
        iconButton(c, {rx + 26, 13, 30, 30}, "repeat", true, t().accent, 16);
        iconButton(c, {rx + 60, 13, 30, 30}, "metronome", false, {}, 16);

        // Displays
        RectF lcd{rx + 104, 8, 392, 40};
        c.box(lcd, t().lcd, 7);
        const auto field = [&](float fx, const char* value, const char* label, float vw, Color col, gfx::Font f = fonts::display) {
            c.text(f, fx, lcd.y + 23, value, col);
            c.text(fonts::tiny, fx + 1, lcd.y + 35, label, t().lcdDim);
            return fx + vw;
        };
        float fx = lcd.x + 14;
        fx = field(fx, "9.2.3", "小节 · 拍 · 格", 82, t().text);
        fx = field(fx, "0:15.7", "时间", 84, t().text);
        fx = field(fx, "128.0", "BPM", 82, t().lcdText);
        fx = field(fx, "4/4", "拍号", 54, t().text);
        field(fx, "Am", "调性", 50, t().text);

        // Scope and master
        RectF scope{lcd.right() + 10, 8, 128, 40};
        c.box(scope, t().lcd, 7);
        std::vector<Point> wave;
        for (int i = 0; i <= 116; i += 2) {
            const float u = static_cast<float>(i) / 116;
            wave.push_back({scope.x + 6 + static_cast<float>(i), scope.cy() - 13 * std::sin(u * 19) * std::cos(u * 5.3f) * (0.6f + 0.4f * std::sin(u * 41))});
        }
        c.polyline(wave, t().play, 1.5f);
        RectF m{scope.right() + 10, 8, 168, 40};
        c.box(m, t().lcd, 7);
        hmeter(c, {m.x + 10, m.y + 9, 148, 6}, 0.82f);
        hmeter(c, {m.x + 10, m.y + 17, 148, 6}, 0.78f);
        c.text(fonts::tiny, m.x + 10, m.y + 35, "-2.8 dB", t().textDim);
        c.text(fonts::tiny, m.right() - 10, m.y + 35, "CPU 12%", t().textDim, Align::right);

        x = w - 12;
        for (const char* i : {"cat.fill", "faders", "piano-roll", "folder-open"}) { x -= 32; iconButton(c, {x, 13, 28, 30}, i, std::string_view(i) == "cat.fill", t().ai, 16); }
        x -= 84;
        raised(c, {x, 13, 74, 30});
        c.icon("export", x + 11, 21, 14, t().text);
        c.text(fonts::body, x + 31, 32.5f, "导出", t().text);
    }

    // ---------------------------------------------------------------- browser
    void browser(Canvas& c, RectF r) {
        c.box(r, t().panel, 6);
        RectF tabs{r.x + 8, r.y + 8, r.w - 16, 28};
        c.box(tabs, t().inset, 6);
        const char* icons[] = {"piano-keys", "sparkle", "waveform", "plugs", "star", "folder"};
        for (int i = 0; i < 6; ++i) {
            const RectF q{tabs.x + 2 + static_cast<float>(i) * 35.6f, tabs.y + 2, 34, 24};
            if (i == 0) raised(c, q);
            c.iconIn(icons[i], q, 15, i == 0 ? t().accent : t().textDim);
        }
        c.box({r.x + 8, r.y + 42, r.w - 16, 26}, t().inset, 6);
        c.icon("magnifying-glass", r.x + 15, r.y + 48.5f, 13, t().textFaint);
        c.text(fonts::small, r.x + 34, r.y + 59, "搜索音色、采样、插件", t().textFaint);

        struct Row { int depth; const char *icon, *name; int color; bool open, star; };
        const Row rows[] = {{0, "folder-open.fill", "芯片合成器", 0, true, false}, {1, "wave-square", "脉冲主音", 6, false, true}, {1, "wave-triangle", "三角贝斯", 6, false, false}, {1, "wave-square", "糖果琶音", 6, false, true}, {1, "waves", "噪声军鼓", 6, false, false},
                            {0, "folder.fill", "FM 合成器", 1, false, false}, {0, "folder-open.fill", "复音合成器", 3, true, false}, {1, "wave-sawtooth", "超级锯齿", 3, false, false}, {1, "wave-sawtooth", "未来贝斯和弦", 3, false, true}, {1, "wave-sine", "暖垫", 3, false, false}, {1, "wave-sine", "808 低音", 3, false, false},
                            {0, "folder.fill", "鼓机", 12, false, false}, {0, "folder.fill", "采样器", 7, false, false}, {0, "folder.fill", "拨弦", 5, false, false}, {0, "folder-open.fill", "VST3 插件", 9, true, false}, {1, "plugs", "Surge XT", 9, false, false}, {1, "plugs", "Dexed", 9, false, false}, {1, "plugs", "Vital", 9, false, true}};
        float y = r.y + 76;
        int i = 0;
        for (const auto& row : rows) {
            const RectF q{r.x + 6, y, r.w - 12, 23};
            if (i == 7) c.box(q, t().raised.withAlpha(0.75f), 5);
            float x = q.x + 6 + static_cast<float>(row.depth) * 16;
            if (row.depth == 0) c.icon(row.open ? "caret-down" : "caret-right", x, q.cy() - 5, 10, t().textFaint);
            x += row.depth == 0 ? 15 : 3;
            c.icon(row.icon, x, q.cy() - 7, 14, t().track(row.color).base);
            c.textIn(i == 7 ? fonts::strong : fonts::body, {x + 21, q.y, q.right() - x - 40, q.h}, row.name, row.depth == 0 || i == 7 ? t().text : t().textDim);
            if (row.star) c.icon("star.fill", q.right() - 17, q.cy() - 5.5f, 11, t().accent.withAlpha(0.8f));
            y += 23;
            ++i;
        }
        RectF p{r.x + 8, r.bottom() - 82, r.w - 16, 74};
        c.box(p, t().inset, 6);
        dsp::Random rnd(7);
        for (int k = 0; k < 96; ++k) {
            const float e = std::exp(-static_cast<float>(k) * 0.022f) * (0.55f + 0.45f * rnd.unit()), x = p.x + 8 + static_cast<float>(k) * 2.08f;
            c.trapezoid(x, 1.5f, p.y + 25 - 18 * e, p.y + 25 - 18 * e, p.y + 25 + 18 * e, p.y + 25 + 18 * e, k < 34 ? t().accent : t().textFaint);
        }
        iconButton(c, {p.x + 6, p.bottom() - 25, 26, 20}, "play.fill", false, {}, 11);
        c.text(fonts::small, p.x + 40, p.bottom() - 11, "超级锯齿 · C4", t().textDim);
    }

    // ---------------------------------------------------------------- arrangement
    struct Clip { int bar, bars; const char* name; int kind; };    // kind 0 drums, 1 bass, 2 chords, 3 melody, 4 audio, 5 arp
    void clipBox(Canvas& c, RectF r, const Clip& k, int color, bool selected, bool ghost, int seed) {
        const auto& col = t().track(color);
        BoxStyle b;
        b.fill = ghost ? t().aiSoft.withAlpha(0.7f) : col.clipTop;
        b.fillBottom = ghost ? Color(0, 0, 0, 0) : col.clipBottom;
        b.radius = 4;
        if (selected) c.glow(r, 4, 7, Color(255, 255, 255, 40));
        c.box(r, b);
        BoxStyle h;
        h.fill = ghost ? t().ai.withAlpha(0.85f) : col.clipHeader;
        h.radius = 4;
        h.corners = gfx::topCorners;
        c.box({r.x, r.y, r.w, 13}, h);
        c.textIn(gfx::Font{gfx::Face::bold, 9.5f}, {r.x + 5, r.y, r.w - 8, 13}, k.name, col.clipTitle);
        const RectF in{r.x + 3, r.y + 16, r.w - 6, r.h - 19};
        const Color n = ghost ? t().ai.lighter(0.4f) : col.note;
        dsp::Random rnd(static_cast<std::uint32_t>(seed * 7919 + 13));
        const int steps = k.bars * 16;
        const float sw = in.w / static_cast<float>(steps);
        const auto note = [&](int step, float len, float pitch) { c.box({in.x + static_cast<float>(step) * sw, in.y + (in.h - 2.6f) * (1 - pitch), std::max(1.5f, sw * len - 0.8f), 2.6f}, n, 1.2f); };
        const int prog[4] = {0, 5, 3, 4};
        for (int s = 0; s < steps; ++s) {
            const int bar = s / 16, in16 = s % 16, root = prog[bar % 4];
            if (k.kind == 0) {
                if (in16 % 4 == 0) note(s, 0.8f, 0.05f);
                if (in16 == 4 || in16 == 12) note(s, 0.8f, 0.38f);
                if (in16 % 2 == 0) note(s, 0.6f, 0.75f);
                if (in16 == 14) note(s, 0.6f, 0.95f);
            } else if (k.kind == 1) {
                if (in16 % 4 != 0 && rnd.unit() < 0.62f) note(s, 1.0f, 0.12f + static_cast<float>(root) * 0.09f + (in16 % 8 == 7 ? 0.35f : 0));
            } else if (k.kind == 2) {
                if (in16 == 0 || in16 == 6 || in16 == 11) for (int v = 0; v < 4; ++v) note(s, in16 == 0 ? 5.4f : 4.4f, 0.15f + static_cast<float>(root) * 0.05f + static_cast<float>(v) * 0.17f);
            } else if (k.kind == 3) {
                const float path = 0.5f + 0.38f * std::sin(static_cast<float>(s) * 0.21f + static_cast<float>(seed)) * std::cos(static_cast<float>(s) * 0.083f);
                if (in16 % 2 == 0 && rnd.unit() < 0.72f) note(s, rnd.unit() < 0.3f ? 3.6f : 1.8f, path);
            } else if (k.kind == 5) {
                note(s, 0.8f, 0.15f + static_cast<float>((s * 3 + root) % 8) * 0.1f);
            }
        }
        if (k.kind == 4) {
            float last = 0.2f;
            for (float x = 0; x < in.w; x += 2) {
                const float phrase = std::max(0.0f, std::sin(x * 0.031f + static_cast<float>(seed)) * 0.7f + 0.42f), v = (0.25f + 0.75f * rnd.unit()) * phrase;
                c.trapezoid(in.x + x, 2, in.cy() - last * in.h * 0.5f, in.cy() - v * in.h * 0.5f, in.cy() + last * in.h * 0.5f, in.cy() + v * in.h * 0.5f, n.withAlpha(0.9f));
                last = v;
            }
        }
        if (selected) c.outline(r, Color(255, 255, 255, 235), 4, 1.5f);
        if (ghost) c.outline(r, t().ai, 4, 1);
    }

    void arrangement(Canvas& c, RectF r) {
        c.box(r, t().panel, 6);
        RectF bar = r;
        bar = {r.x + 8, r.y, r.w - 16, 38};
        c.icon("stack", bar.x + 2, bar.cy() - 8, 16, t().accent);
        c.textIn(fonts::title, {bar.x + 25, bar.y, 60, bar.h}, "编排", t().text);
        float x = bar.x + 72;
        c.box({x, bar.y + 6, 158, 26}, t().inset, 6);
        const char* tools[] = {"cursor", "pencil-simple", "eraser", "scissors", "speaker-x"};
        for (int i = 0; i < 5; ++i) {
            const RectF q{x + 2 + static_cast<float>(i) * 31, bar.y + 8, 30, 22};
            if (i == 0) raised(c, q);
            c.iconIn(tools[i], q, 14, i == 0 ? t().accent : t().textDim);
        }
        x += 166;
        chip(c, {x, bar.y + 6, 92, 26}, "1/4 拍", true, "magnet-straight");
        x += 100;
        flatIcon(c, {x, bar.y + 6, 28, 26}, "bezier-curve");
        flatIcon(c, {x + 30, bar.y + 6, 28, 26}, "arrow-line-down", true);
        c.box({r.right() - 150, bar.cy() - 2, 90, 4}, t().inset, 2);
        c.box({r.right() - 150, bar.cy() - 2, 38, 4}, t().accent, 2);
        c.circle(r.right() - 112, bar.cy(), 6, t().text);
        c.icon("magnifying-glass-minus", r.right() - 170, bar.cy() - 7, 14, t().textFaint);
        c.icon("magnifying-glass-plus", r.right() - 52, bar.cy() - 7, 14, t().textFaint);

        const float headW = 204, top = r.y + 38, rulerH = 34, rowH = 46;
        RectF grid{r.x + headW, top + rulerH, r.w - headW - 6, r.h - 38 - rulerH - 6};
        const float barW = grid.w / 20.0f;
        // Ruler with sections
        c.box({grid.x, top, grid.w, rulerH}, t().inset, 5);
        struct Section { int bar, bars; const char* name; int color; };
        for (const Section& s : {Section{0, 4, "前奏", 6}, Section{4, 8, "主歌", 4}, Section{12, 8, "副歌", 0}}) {
            const RectF q{grid.x + static_cast<float>(s.bar) * barW + 1, top + 2, static_cast<float>(s.bars) * barW - 2, 13};
            c.box(q, t().track(s.color).base.withAlpha(0.28f), 3);
            c.box({q.x, q.y, 3, q.h}, t().track(s.color).base, 1.5f);
            c.textIn(gfx::Font{gfx::Face::bold, 9.5f}, q.inset(8, 0), s.name, t().track(s.color).base.lighter(0.4f));
        }
        c.box({grid.x + 8 * barW, top + 18, 4 * barW, 5}, t().loop.withAlpha(0.9f), 2.5f);
        for (int i = 0; i < 20; ++i) c.text(fonts::tiny, grid.x + static_cast<float>(i) * barW + 4, top + 31, std::to_string(i + 1), i % 4 == 0 ? t().text : t().textFaint);

        struct Track { const char *name, *icon; int color; float vol, pan, level; bool mute, solo, arm; std::vector<Clip> clips; };
        const std::vector<Track> tracks = {
            {"鼓组", "drum.fill", 12, 0.72f, 0.5f, 0.8f, false, false, false, {{2, 2, "引子鼓", 0}, {4, 4, "主歌鼓", 0}, {8, 4, "主歌鼓", 0}, {12, 8, "副歌鼓", 0}}},
            {"贝斯", "guitar.fill", 1, 0.66f, 0.5f, 0.7f, false, false, false, {{4, 4, "跳根音", 1}, {8, 4, "跳根音", 1}, {12, 8, "八度推进", 1}}},
            {"电钢琴", "piano-keys.fill", 7, 0.6f, 0.42f, 0.55f, false, false, false, {{0, 4, "云层", 2}, {4, 8, "切分和弦", 2}, {12, 8, "切分和弦 亮", 2}}},
            {"芯片主音", "game-controller.fill", 4, 0.7f, 0.5f, 0.85f, false, false, true, {{4, 4, "主旋律 A", 3}, {8, 4, "主旋律 B", 3}, {12, 8, "副歌旋律", 3}}},
            {"糖果琶音", "sparkle.fill", 6, 0.55f, 0.63f, 0.5f, false, false, false, {{0, 4, "星点", 5}, {8, 4, "星点", 5}, {12, 8, "星点 密", 5}}},
            {"弦乐铺底", "waves", 9, 0.5f, 0.5f, 0.42f, false, false, false, {{0, 4, "弦乐", 2}, {12, 8, "AI 建议 · 副歌弦乐", 2}}},
            {"人声", "microphone-stage.fill", 11, 0.74f, 0.5f, 0.66f, false, false, false, {{4, 4, "主唱 主歌 1", 4}, {8, 3, "主唱 主歌 2", 4}, {12, 4, "主唱 副歌", 4}, {16, 4, "主唱 副歌 2", 4}}},
            {"氛围", "cloud.fill", 14, 0.4f, 0.5f, 0.2f, true, false, false, {{0, 6, "雨声", 4}, {11, 1, "上升", 4}}}};
        {
            const gfx::ScopedClip clip(c, {r.x, grid.y, r.w - 4, grid.h});
            c.box(grid, t().laneA, 0);
            for (std::size_t i = 0; i < tracks.size(); ++i) {
                const float y = grid.y + static_cast<float>(i) * rowH;
                if (i % 2) c.rect({grid.x, y, grid.w, rowH}, t().laneB);
                if (i == 3) c.rect({grid.x, y, grid.w, rowH}, t().track(tracks[i].color).laneTint);
            }
            c.rect({grid.x + 8 * barW, grid.y, 4 * barW, grid.h}, t().loop.withAlpha(0.045f));
            for (int i = 0; i <= 80; ++i) c.rect({grid.x + static_cast<float>(i) * barW / 4, grid.y, 1, grid.h}, i % 16 == 0 ? t().gridBar : i % 4 == 0 ? t().gridBeat : t().gridSub);
            for (std::size_t i = 0; i < tracks.size(); ++i) {
                const auto& k = tracks[i];
                const float y = grid.y + static_cast<float>(i) * rowH;
                const auto& col = t().track(k.color);
                RectF h{r.x + 6, y + 1, headW - 12, rowH - 2};
                c.box(h, i == 3 ? t().raised : t().panelHeader, 5);
                BoxStyle stripe;
                stripe.fill = col.base;
                stripe.radius = 5;
                stripe.corners = gfx::topLeft | gfx::bottomLeft;
                c.box({h.x, h.y, 5, h.h}, stripe);
                c.icon(k.icon, h.x + 12, h.y + 6, 16, col.base);
                c.textIn(fonts::strong, {h.x + 34, h.y + 5, 70, 18}, k.name, k.mute ? t().textFaint : t().text);
                led(c, h.x + 112, h.y + 14, !k.mute, t().good);
                const auto pill = [&](float bx, const char* s, bool on, Color cc) {
                    c.box({bx, h.y + 6, 17, 16}, on ? cc : t().inset, 4);
                    c.textIn(gfx::Font{gfx::Face::bold, 9.5f}, {bx, h.y + 6, 17, 16}, s, on ? t().textOnAccent : t().textFaint, Align::center);
                };
                pill(h.x + 121, "S", k.solo, t().solo);
                pill(h.x + 141, "R", k.arm, t().record);
                c.box({h.x + 34, h.y + 31, 118, 4}, t().inset, 2);
                c.box({h.x + 34, h.y + 31, 118 * k.vol, 4}, k.mute ? t().textFaint : col.base, 2);
                c.shadow({h.x + 34 + 118 * k.vol - 5, h.y + 29, 10, 10}, 5, 3, Color(8, 11, 14, 120));
                c.circle(h.x + 34 + 118 * k.vol, h.y + 33, 5, t().text);
                knob(c, h.right() - 21, h.y + 23, 11, k.pan, col.base, true);
                meter(c, {h.right() - 6, h.y + 5, 3, h.h - 10}, k.mute ? 0 : k.level, k.level + 0.08f);
                int n = 0;
                for (const auto& q : k.clips) {
                    const RectF b{grid.x + static_cast<float>(q.bar) * barW + 1, y + 1.5f, static_cast<float>(q.bars) * barW - 1.5f, rowH - 3};
                    const gfx::ScopedAlpha dim(c, k.mute ? 0.45f : 1.0f);
                    clipBox(c, b, q, k.color, i == 3 && n == 1, i == 5 && n == 1, static_cast<int>(i) * 10 + n);
                    ++n;
                }
            }
            const float ph = grid.x + 9.35f * barW;
            c.gradient({ph - 26, grid.y, 26, grid.h}, t().playhead.withAlpha(0), t().playhead.withAlpha(0.10f), true);
            c.rect({ph, grid.y, 1.5f, grid.h}, t().playhead);
        }
        const float ph = grid.x + 9.35f * barW;
        c.box({ph - 5, top + 24, 11, 10}, t().playhead, 3);
    }

    // ---------------------------------------------------------------- dock
    void dockTabs(Canvas& c, RectF r, int active) {
        const char* names[] = {"钢琴卷帘", "步进", "混音台", "设备链", "音频"};
        const char* icons[] = {"piano-roll", "grid-four", "faders", "plugs-connected", "waveform"};
        float x = r.x + 8;
        for (int i = 0; i < 5; ++i) {
            const float w = c.measure(fonts::body, names[i]) + 40;
            const RectF q{x, r.y + 5, w, 26};
            if (i == active) raised(c, q);
            c.icon(icons[i], q.x + 10, q.cy() - 7, 14, i == active ? t().accent : t().textFaint);
            c.textIn(i == active ? fonts::strong : fonts::body, {q.x + 29, q.y, w - 32, q.h}, names[i], i == active ? t().text : t().textDim);
            x += w + 4;
        }
    }

    void pianoRoll(Canvas& c, RectF r) {
        c.box(r, t().panel, 6);
        dockTabs(c, r, 0);
        float x = r.x + 470;
        chip(c, {x, r.y + 6, 84, 24}, "1/16", true, "magnet-straight");
        chip(c, {x + 92, r.y + 6, 100, 24}, "A 小调", true, "music-notes");
        flatIcon(c, {x + 200, r.y + 6, 26, 24}, "magic-wand");
        flatIcon(c, {x + 228, r.y + 6, 26, 24}, "eye", true);
        // AI suggestion bar
        RectF ai{r.right() - 306, r.y + 5, 298, 26};
        c.box(ai, t().aiSoft, 13);
        c.icon("sparkle.fill", ai.x + 10, ai.cy() - 6.5f, 13, t().ai);
        c.textIn(fonts::small, {ai.x + 29, ai.y, 120, ai.h}, "AI 建议 8 个音符", t().text);
        c.box({ai.x + 144, ai.y + 3, 76, 20}, t().ai, 10);
        c.textIn(gfx::Font{gfx::Face::bold, 11}, {ai.x + 144, ai.y + 3, 76, 20}, "接受 Tab", t().textOnAccent, Align::center);
        c.textIn(fonts::small, {ai.x + 224, ai.y + 3, 70, 20}, "放弃 Esc", t().textDim, Align::center);

        const float keysW = 58, velH = 58, rowH = 13;
        RectF grid{r.x + 6 + keysW, r.y + 56, r.w - keysW - 12, r.h - 56 - velH - 12};
        const int rows = static_cast<int>(std::ceil(grid.h / rowH)), top = 86;
        const float stepW = grid.w / 64;
        c.box({grid.x, r.y + 36, grid.w, 18}, t().inset, 4);
        for (int i = 0; i < 16; ++i) c.text(fonts::tiny, grid.x + static_cast<float>(i) * 4 * stepW + 4, r.y + 49, i % 4 == 0 ? std::to_string(9 + i / 4) : std::to_string(9 + i / 4) + "." + std::to_string(i % 4 + 1), i % 4 == 0 ? t().text : t().textFaint);
        {
            const gfx::ScopedClip clip(c, {r.x + 6, grid.y, r.w - 12, grid.h});
            for (int i = 0; i < rows; ++i) {
                const int pitch = top - i, pc = pitch % 12;
                const bool black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10, in = pc == 9 || pc == 11 || pc == 0 || pc == 2 || pc == 4 || pc == 5 || pc == 7;
                const float y = grid.y + static_cast<float>(i) * rowH;
                c.rect({grid.x, y, grid.w, rowH}, pc == 9 ? t().rowRoot : in ? t().rowWhite : t().rowOutside);
                c.rect({grid.x, y + rowH - 1, grid.w, 1}, t().gridSub.withAlpha(0.6f));
                BoxStyle key;
                key.fill = pitch == 76 ? t().keyDown : black ? t().keyBlack : t().keyWhite;
                key.radius = 3;
                key.corners = gfx::topRight | gfx::bottomRight;
                c.box({r.x + 6, y + 0.5f, black ? 36.0f : keysW - 2, rowH - 1}, key);
                if (pc == 0) c.textIn(fonts::tiny, {r.x + 6, y, keysW - 7, rowH}, "C" + std::to_string(pitch / 12 - 1), t().keyText, Align::right);
            }
            for (int i = 0; i <= 64; ++i) c.rect({grid.x + static_cast<float>(i) * stepW, grid.y, 1, grid.h}, i % 16 == 0 ? t().gridBar : i % 4 == 0 ? t().gridBeat : t().gridSub);
            struct N { float s, l; int p, v; bool sel, ghost; };
            const N notes[] = {{0, 3, 69, 96, false, false}, {3, 1, 72, 80, false, false}, {4, 3, 76, 110, false, false}, {8, 2, 74, 90, false, false}, {10, 2, 72, 84, false, false}, {12, 4, 71, 98, false, false}, {16, 3, 72, 100, false, false}, {19, 1, 74, 78, false, false}, {20, 4, 76, 112, true, false}, {24, 2, 79, 104, true, false}, {26, 2, 76, 88, true, false}, {28, 4, 74, 95, false, false},
                               {32, 3, 77, 102, false, false}, {35, 1, 76, 82, false, false}, {36, 4, 74, 96, false, false}, {40, 2, 72, 86, false, false}, {42, 2, 74, 90, false, false}, {44, 4, 76, 106, false, false}, {48, 6, 69, 100, false, false}, {54, 2, 71, 84, false, false}, {56, 2, 72, 90, false, true}, {58, 2, 74, 94, false, true}, {60, 1, 76, 98, false, true}, {61, 1, 77, 100, false, true}, {62, 1, 79, 104, false, true}, {63, 1, 81, 110, false, true}, {32, 4, 69, 70, false, true}, {44, 4, 72, 70, false, true}};
            const auto& col = t().track(4);
            for (const auto& n : notes) {
                const RectF b{grid.x + n.s * stepW + 1, grid.y + static_cast<float>(top - n.p) * rowH + 1, n.l * stepW - 1.5f, rowH - 2};
                if (n.ghost) {
                    c.box(b, t().ai.withAlpha(0.30f), 3);
                    c.outline(b, t().ai, 3, 1);
                    continue;
                }
                const bool playing = n.p == 76 && n.s == 20;
                if (playing) c.glow(b, 3, 12, col.base.withAlpha(0.5f));
                BoxStyle s;
                const float v = static_cast<float>(n.v) / 127;
                s.fill = playing ? Color(255, 255, 255) : col.base.mix(t().rowOutside, 0.42f * (1 - v)).lighter(n.sel ? 0.35f : 0.06f);
                s.fillBottom = playing ? col.base.lighter(0.6f) : s.fill.darker(0.07f);
                s.radius = 2.5f;
                c.box(b, s);
                if (n.sel) c.outline(b, Color(255, 255, 255, 230), 2.5f, 1.2f);
                if (b.w > 24) c.textIn(gfx::Font{gfx::Face::bold, 9}, b.inset(4, 0), std::string(1, "CCDDEFFGGAAB"[n.p % 12]) + std::to_string(n.p / 12 - 1), t().textOnAccent.withAlpha(0.75f));
            }
            const float ph = grid.x + 21.6f * stepW;
            c.gradient({ph - 30, grid.y, 30, grid.h}, t().playhead.withAlpha(0), t().playhead.withAlpha(0.10f), true);
            c.rect({ph, grid.y, 1.5f, grid.h}, t().playhead);
            for (const Point& q : {Point{8, -12}, Point{14, -20}, Point{-4, -16}, Point{19, -7}, Point{3, -25}, Point{11, -31}, Point{24, -18}}) {   // note sparkles: little squares
                const float s = 3.2f - std::abs(q.y) * 0.05f;
                c.rect({ph + q.x, grid.y + static_cast<float>(top - 76) * rowH + 4 + q.y, s, s}, t().track(4).base.lighter(0.35f).withAlpha(0.95f - std::abs(q.y) * 0.02f));
            }
            // Velocity lane
        }
        RectF vel{grid.x, grid.bottom() + 6, grid.w, velH};
        c.box(vel, t().inset, 4);
        c.text(fonts::small, r.x + 14, vel.y + 16, "力度", t().textDim);
        const int vs[] = {0, 3, 4, 8, 10, 12, 16, 19, 20, 24, 26, 28, 32, 35, 36, 40, 42, 44, 48, 54};
        dsp::Random rnd(5);
        for (const int s : vs) {
            const float v = 0.45f + 0.5f * rnd.unit(), x0 = grid.x + static_cast<float>(s) * stepW + 3, h = (velH - 12) * v;
            const bool sel = s == 20 || s == 24 || s == 26;
            c.box({x0 - 1.25f, vel.bottom() - 4 - h, 2.5f, h}, (sel ? t().text : t().track(4).base).withAlpha(0.65f), 1.2f);
            c.circle(x0, vel.bottom() - 4 - h, 3.6f, sel ? t().text : t().track(4).base);
        }
    }

    // ---------------------------------------------------------------- AI panel
    void aiPanel(Canvas& c, RectF r) {
        c.box(r, t().panel, 6);
        c.box({r.x + 10, r.y + 10, 40, 40}, t().aiSoft, 12);
        c.sprite("cat", r.x + 17, r.y + 18, 1.5f);
        c.text(fonts::title, r.x + 60, r.y + 27, "AI 助手", t().text);
        led(c, r.x + 64, r.y + 41, true, t().good);
        c.text(fonts::small, r.x + 74, r.y + 45, "Claude 已连接 · 正在写和声", t().textDim);
        flatIcon(c, {r.right() - 36, r.y + 14, 26, 26}, "gear-six");
        c.box({r.x + 60, r.y + 54, r.w - 70, 4}, t().inset, 2);
        c.box({r.x + 60, r.y + 54, (r.w - 70) * 0.64f, 4}, t().ai, 2);

        float y = r.y + 74;
        const auto bubble = [&](const char* text, bool me) {
            const float maxW = r.w - 64;
            float w = 0;
            for (const auto& l : ui.gfx.text.wrap(fonts::body, text, maxW - 24)) w = std::max(w, c.measure(fonts::body, l));
            const float h = c.textBlock(fonts::body, {0, 0, maxW - 24, 0}, text, t().text, true) + 14;
            const RectF b{me ? r.right() - 12 - w - 24 : r.x + 12, y, w + 24, h};
            BoxStyle s;
            s.fill = me ? t().accent : t().raised;
            s.radius = 10;
            s.corners = static_cast<std::uint8_t>(me ? gfx::allCorners & ~gfx::bottomRight : gfx::allCorners & ~gfx::bottomLeft);
            c.box(b, s);
            c.textBlock(fonts::body, {b.x + 12, b.y + 7, w + 4, h}, text, me ? t().textOnAccent : t().text);
            y += h + 8;
        };
        bubble("主歌结尾加一段上行填充，带进副歌", true);
        bubble("好喵～第 12 小节后半补了 8 个音，沿 A 小调往上爬，正好落进副歌第一拍。先以建议的形式放在卷帘里，按 Tab 收下。", false);
        bubble("弦乐铺底也来一轨，别盖过人声", true);
        bubble("写好啦，低八度铺在 -14 dB，2.8 kHz 让出了一点位置。", false);

        RectF list{r.x + 10, r.bottom() - 306, r.w - 20, 196};
        c.text(fonts::strong, list.x + 2, list.y - 10, "操作记录", t().text);
        c.text(fonts::small, list.right() - 2, list.y - 10, "撤销本轮", t().ai, Align::right);
        struct Act { const char *icon, *title, *sub; int state; };
        float ay = list.y;
        for (const Act& a : {Act{"eye", "读取 主旋律 B", "clip_read · 37 个音符", 0}, Act{"check-circle.fill", "写入建议 +8 音符", "notes_write · 第 12 小节", 1}, Act{"check-circle.fill", "新建轨道 弦乐铺底", "track_add", 1}, Act{"check-circle.fill", "EQ 频段 3  -3.5 dB", "device_set · 均衡器", 1}, Act{"circle-notch", "渲染试听", "render_preview · 72%", 2}}) {
            c.box({list.x, ay, list.w, 36}, a.state == 2 ? t().aiSoft.withAlpha(0.6f) : t().panelHeader, 6);
            c.icon(a.icon, list.x + 10, ay + 11, 14, a.state == 0 ? t().textFaint : a.state == 1 ? t().good : t().ai);
            c.text(fonts::body, list.x + 32, ay + 16, a.title, t().text);
            c.text(fonts::tiny, list.x + 32, ay + 29, a.sub, t().textFaint);
            if (a.state == 1) c.icon("arrow-counter-clockwise", list.right() - 24, ay + 11, 14, t().textDim);
            ay += 39;
        }
        RectF in{r.x + 10, r.bottom() - 92, r.w - 20, 82};
        c.box(in, t().inset, 10);
        c.box({in.x + 8, in.y + 8, 92, 19}, t().raised, 9.5f);
        c.icon("piano-roll", in.x + 15, in.y + 12, 11, t().track(4).base);
        c.text(fonts::small, in.x + 31, in.y + 21, "主旋律 B", t().text);
        c.text(fonts::body, in.x + 12, in.y + 47, "想让这首歌变成什么样？", t().textFaint);
        c.circle(in.right() - 20, in.bottom() - 20, 13, t().ai);
        c.icon("paper-plane-tilt.fill", in.right() - 27.5f, in.bottom() - 27, 14, t().textOnAccent);
    }

    // ---------------------------------------------------------------- mixer, steps, devices
    void mixer(Canvas& c, RectF r) {
        c.box(r, t().panel, 6);
        dockTabs(c, r, 2);
        struct S { const char* name; int color; float vol, pan, l; };
        const S strips[] = {{"鼓组", 12, 0.74f, 0.5f, 0.82f}, {"贝斯", 1, 0.68f, 0.5f, 0.7f}, {"电钢琴", 7, 0.6f, 0.4f, 0.52f}, {"芯片主音", 4, 0.71f, 0.5f, 0.86f}, {"糖果琶音", 6, 0.55f, 0.65f, 0.47f}, {"弦乐铺底", 9, 0.48f, 0.5f, 0.4f}, {"人声", 11, 0.75f, 0.5f, 0.66f}, {"氛围", 14, 0.4f, 0.5f, 0.12f}, {"混响", 5, 0.62f, 0.5f, 0.36f}, {"延迟", 8, 0.58f, 0.5f, 0.28f}};
        float x = r.x + 8;
        const float y = r.y + 40, h = r.h - 48;
        for (int i = 0; i <= 10; ++i) {
            const bool master = i == 10, sel = i == 3;
            if (master) x += 10;
            const S s = master ? S{"主输出", 15, 0.75f, 0.5f, 0.88f} : strips[i];
            const auto& col = t().track(s.color);
            const RectF b{x, y, 78, h};
            c.box(b, sel ? t().raised : t().panelHeader, 6);
            BoxStyle cap;
            cap.fill = col.base;
            cap.radius = 6;
            cap.corners = gfx::topCorners;
            c.box({b.x, b.y, b.w, 20}, cap);
            c.textIn(gfx::Font{gfx::Face::bold, 11}, {b.x + 4, b.y, b.w - 8, 20}, s.name, t().textOnAccent, Align::center);
            float iy = b.y + 26;
            const char* fx[] = {i == 3 ? "芯片合成器" : i == 0 ? "鼓机" : "复音合成器", "均衡器", "压缩器"};
            for (int k = 0; k < 3; ++k) {
                c.box({b.x + 5, iy, b.w - 10, 17}, k < 2 || i % 2 ? t().raised : t().inset, 4);
                if (k < 2 || i % 2) {
                    c.textIn(fonts::tiny, {b.x + 14, iy, b.w - 20, 17}, fx[k], t().text);
                    c.circle(b.x + 10, iy + 8.5f, 2, t().good);
                }
                iy += 19;
            }
            knob(c, b.x + 22, iy + 17, 12, 0.3f + 0.06f * static_cast<float>(i % 5), t().track(5).base);
            knob(c, b.x + 56, iy + 17, 12, 0.2f + 0.08f * static_cast<float>(i % 4), t().track(8).base);
            c.text(fonts::tiny, b.x + 22, iy + 40, "混响", t().textFaint, Align::center);
            c.text(fonts::tiny, b.x + 56, iy + 40, "延迟", t().textFaint, Align::center);
            iy += 50;
            c.box({b.x + 12, iy + 4, b.w - 24, 4}, t().inset, 2);
            c.box({std::min(b.cx(), b.x + 12 + (b.w - 24) * s.pan), iy + 4, std::abs((b.w - 24) * (s.pan - 0.5f)) + 1, 4}, col.base, 2);
            c.circle(b.x + 12 + (b.w - 24) * s.pan, iy + 6, 5, t().text);
            iy += 18;
            const RectF f{b.x + 24, iy, 5, b.bottom() - iy - 52};
            c.box(f, t().inset, 2.5f);
            const float fy = f.bottom() - f.h * s.vol;
            c.box({f.x, fy, f.w, f.bottom() - fy}, col.base.withAlpha(0.75f), 2.5f);
            BoxStyle hd;
            hd.fill = t().raised.lighter(0.32f);
            hd.fillBottom = t().raised.lighter(0.08f);
            hd.radius = 4;
            hd.shadow = Color(8, 11, 14, 130);
            hd.shadowBlur = 5;
            hd.shadowY = 2;
            c.box({f.cx() - 11, fy - 9, 22, 18}, hd);
            c.box({f.cx() - 7, fy - 0.75f, 14, 1.5f}, col.base, 0.7f);
            meter(c, {b.x + 48, iy, 6, f.h}, s.l, s.l + 0.07f);
            meter(c, {b.x + 56, iy, 6, f.h}, s.l - 0.04f, s.l + 0.05f);
            c.text(fonts::tiny, b.cx(), b.bottom() - 34, juce::String(20 * std::log10(s.vol / 0.75) * 2, 1).toStdString() + " dB", t().textDim, Align::center);
            const char* ms[] = {"M", "S", "R"};
            for (int k = 0; k < 3; ++k) {
                const RectF q{b.x + 7 + static_cast<float>(k) * 22, b.bottom() - 25, 20, 18};
                const bool on = (k == 0 && i == 7) || (k == 2 && i == 3);
                c.box(q, on ? (k == 0 ? t().mute : t().record) : t().inset, 4);
                c.textIn(gfx::Font{gfx::Face::bold, 10}, q, ms[k], on ? t().textOnAccent : t().textFaint, Align::center);
            }
            x += 82;
        }
        // Device chain
        RectF d{x + 8, y, r.right() - x - 16, h};
        if (d.w < 200) return;
        c.box(d, t().inset, 6);
        RectF synth{d.x + 8, d.y + 8, d.w - 16, h * 0.56f - 12};
        c.box(synth, t().panelHeader, 6);
        led(c, synth.x + 14, synth.y + 15, true, t().good);
        c.text(fonts::strong, synth.x + 26, synth.y + 19.5f, "芯片合成器", t().text);
        chip(c, {synth.right() - 132, synth.y + 5, 104, 21}, "脉冲主音");
        c.icon("dots-three-vertical", synth.right() - 22, synth.y + 8, 15, t().textFaint);
        RectF wv{synth.x + 10, synth.y + 34, 150, 74};
        c.box(wv, t().lcd, 6);
        std::vector<Point> sq;
        for (int k = 0; k < 4; ++k) {
            const float x0 = wv.x + 10 + static_cast<float>(k) * 33;
            for (const Point& q : {Point{0, 20}, Point{0, -20}, Point{9, -20}, Point{9, 20}, Point{33, 20}}) sq.push_back({x0 + q.x, wv.cy() + q.y});
        }
        c.polyline(sq, t().track(4).base, 2);
        const char* kn[] = {"占空比", "失谐", "琶音", "颤音", "起音", "衰减", "延音", "释音"};
        const float kv[] = {0.25f, 0.4f, 0.6f, 0.32f, 0.05f, 0.45f, 0.7f, 0.38f};
        for (int k = 0; k < 8; ++k) {
            const float kx = wv.right() + 34 + static_cast<float>(k % 4) * 54, ky = synth.y + 52 + static_cast<float>(k / 4) * 58;
            if (kx + 20 > synth.right()) continue;
            knob(c, kx, ky, 16, kv[k], t().track(4).base);
            c.text(fonts::tiny, kx, ky + 27, kn[k], t().textDim, Align::center);
        }
        RectF eq{d.x + 8, synth.bottom() + 8, d.w - 16, d.bottom() - synth.bottom() - 16};
        c.box(eq, t().panelHeader, 6);
        led(c, eq.x + 14, eq.y + 15, true, t().good);
        c.text(fonts::strong, eq.x + 26, eq.y + 19.5f, "均衡器", t().text);
        RectF g{eq.x + 10, eq.y + 30, eq.w - 20, eq.h - 40};
        c.box(g, t().lcd, 6);
        std::vector<Point> spec, curve;
        dsp::Random rnd(3);
        for (float u = 0; u <= 1.0001f; u += 0.02f) {
            spec.push_back({g.x + g.w * u, g.bottom() - g.h * (0.18f + 0.5f * std::exp(-u * 2.2f) + 0.12f * rnd.unit())});
            const float db = -0.75f * std::exp(-u * 26) - 0.22f * std::exp(-std::pow((u - 0.62f) * 9, 2.0f)) + 0.26f * std::exp(-std::pow((u - 0.33f) * 8, 2.0f)) + 0.18f / (1 + std::exp(-(u - 0.86f) * 26));
            curve.push_back({g.x + g.w * u, g.cy() - g.h * 0.42f * db});
        }
        c.area(spec, g.bottom(), t().track(6).base.withAlpha(0.35f), t().track(6).base.withAlpha(0.04f));
        c.polyline(curve, t().text, 2);
        for (const Point& q : {Point{0.33f, 0.26f}, Point{0.62f, -0.22f}, Point{0.9f, 0.15f}}) {
            const float bx = g.x + g.w * q.x, by = g.cy() - g.h * 0.42f * q.y;
            c.glow({bx - 3, by - 3, 6, 6}, 3, 9, t().accent.withAlpha(0.4f));
            c.circle(bx, by, 5.5f, t().accent, Color(255, 255, 255), 1.5f);
        }
    }

    void steps(Canvas& c, RectF r) {   // channel rack
        c.box(r, t().panel, 6);
        dockTabs(c, r, 1);
        chip(c, {r.right() - 236, r.y + 6, 110, 24}, "主歌鼓", true, "drum.fill");
        chip(c, {r.right() - 118, r.y + 6, 110, 24}, "摇摆 18%", false, "wave-sine");
        const char* names[] = {"底鼓", "军鼓", "拍手", "闭镲", "开镲", "通鼓", "铃铛"};
        const char* pats[] = {"x...x...x...x..xx...x...x...x.x.", "....x.......x.......x.......x..x", "............x...............x...", "x.x.x.x.x.x.x.xxx.x.x.x.x.x.xxxx", "..x...x...x...x...x...x...x...x.", "..............................xx", "x..x..x..x..x...x..x..x..x..x..."};
        const float rowH = std::min(40.0f, (r.h - 48) / 7), x0 = r.x + 212, sw = (r.w - 224) / 32;
        for (int i = 0; i < 7; ++i) {
            const float y = r.y + 42 + static_cast<float>(i) * rowH;
            led(c, r.x + 18, y + rowH / 2, i != 5, t().good);
            knob(c, r.x + 40, y + rowH / 2, 11, 0.5f, t().accent, true);
            knob(c, r.x + 68, y + rowH / 2, 11, 0.62f + 0.04f * static_cast<float>(i % 3), t().accent);
            raised(c, {r.x + 88, y + 5, 112, rowH - 10}, false, {}, 6);
            c.box({r.x + 88, y + 9, 3, rowH - 18}, t().track(12 - i).base, 1.5f);
            c.textIn(fonts::body, {r.x + 100, y + 5, 90, rowH - 10}, names[i], t().text);
            for (int s = 0; s < 32; ++s) {
                const bool on = pats[i][s] == 'x', alt = (s / 4) % 2 == 1, now = s == 9;
                const RectF q{x0 + static_cast<float>(s) * sw + 1.5f + static_cast<float>(s / 4) * 0.0f, y + 5, sw - 3, rowH - 10};
                BoxStyle b;
                b.radius = 5;
                if (on) {
                    const Color col = t().track(12 - i).base;
                    b.fill = col.lighter(now ? 0.6f : 0.18f);
                    b.fillBottom = col.lighter(now ? 0.3f : 0.0f);
                    if (now) c.glow(q, 5, 9, col.withAlpha(0.55f));
                } else {
                    b.fill = alt ? Color::hex(0x56505a) : Color::hex(0x46545f);
                    b.fillBottom = b.fill.darker(0.08f);
                    if (now) b.fill = b.fill.lighter(0.15f);
                }
                b.highlight = Color(255, 255, 255, on ? 60 : 14);
                c.box(q, b);
            }
        }
    }

    // ---------------------------------------------------------------- states and motion
    void sheet(Canvas& c) {
        c.rect(area(), t().window);
        const auto title = [&](float x, float y, const char* s) { c.text(fonts::title, x, y, s, t().text); };
        const auto cap = [&](float x, float y, const char* s) { c.text(fonts::small, x, y, s, t().textFaint, Align::center); };
        c.box({12, 12, 736, 196}, t().panel, 8);
        title(28, 40, "控件状态");
        const char* states[] = {"常态", "悬停", "按下", "选中", "禁用"};
        for (int i = 0; i < 5; ++i) {
            const float x = 40 + static_cast<float>(i) * 142;
            const bool on = i == 3;
            const gfx::ScopedAlpha dim(c, i == 4 ? 0.4f : 1.0f);
            RectF b{x, 60, 104, 30};
            if (i == 1) { c.glow(b, 6, 8, Color(255, 255, 255, 26)); }
            if (i == 2) b = b.inset(2, 1.5f);
            BoxStyle s;
            const Color base = on ? t().accent : i == 1 ? t().raisedHover : i == 2 ? t().raisedPressed : t().raised;
            s.fill = base.lighter(i == 2 ? 0 : 0.05f);
            s.fillBottom = base.darker(i == 2 ? 0 : 0.05f);
            s.radius = 6;
            s.highlight = i == 2 ? Color(0, 0, 0, 0) : t().highlight;
            s.shadow = Color(8, 11, 14, i == 2 ? 20 : 80);
            s.shadowBlur = i == 1 ? 7.0f : 4.0f;
            s.shadowY = i == 1 ? 2.5f : 1.0f;
            c.box(b, s);
            if (i == 2) c.ripple(b, 6, b.x + 70, b.cy(), 58, 46, Color(255, 255, 255, 120));
            c.textIn(fonts::strong, b, "量化音符", on ? t().textOnAccent : t().text, Align::center);
            cap(x + 52, 106, states[i]);
            knob(c, x + 22, 142, i == 1 ? 19.0f : 18.0f, 0.62f, on ? t().accent : t().track(6).base);
            c.box({x + 58, 134, 34, 18}, on || i == 1 ? t().good : t().inset, 9);
            c.circle(on || i == 1 ? x + 83 : x + 67, 143, i == 2 ? 6.0f : 7.0f, t().text);
        }
        c.box({12, 220, 736, 330}, t().panel, 8);
        title(28, 248, "动效：像素质感只出现在运动里");
        // Dissolve
        for (int i = 0; i < 5; ++i) {
            const RectF b{40 + static_cast<float>(i) * 142, 266, 124, 50};
            const float p = static_cast<float>(i) * 0.23f;
            c.setDissolve(p);
            clipBox(c, b, {0, 2, "主旋律 A", 3}, 4, false, false, 41);
            c.setDissolve(0);
            if (i > 0) {
                dsp::Random rnd(static_cast<std::uint32_t>(i) * 77);
                for (int k = 0; k < i * 7; ++k) {
                    const float s = 3.2f * rnd.unit() + 1.2f;
                    c.rect({b.x + rnd.unit() * b.w, b.y - 14 * p * rnd.unit() * 1.6f + rnd.unit() * b.h * 0.9f, s, s}, t().track(4).base.lighter(0.25f).withAlpha(0.8f - 0.15f * static_cast<float>(i)));
                }
            }
        }
        cap(380, 332, "删除：碎成小方块散开（180 ms）");
        for (int i = 0; i < 5; ++i) {
            const RectF b{40 + static_cast<float>(i) * 142, 346, 124, 50};
            c.box(b, t().lcd, 6);
            const gfx::ScopedClip clip(c, b);
            meter(c, {b.x + 12, b.y + 8, 8, 36}, 0.7f, 0.8f);
            knob(c, b.x + 48, b.cy(), 15, 0.6f, t().accent);
            c.text(fonts::strong, b.x + 72, b.cy() + 4.5f, "混音台", t().text);
            c.wipe(b, static_cast<float>(i) * 0.26f, t().panelHeader, Canvas::Wipe::leftToRight);
        }
        cap(380, 412, "切换面板：像素帘从左到右揭开（160 ms）");
        for (int i = 0; i < 5; ++i) {
            const RectF b{40 + static_cast<float>(i) * 142, 426, 124, 34};
            raised(c, b, false, {}, 8);
            c.ripple(b, 8, b.x + 34, b.cy(), 8 + static_cast<float>(i) * 32, 34, t().ai.withAlpha(0.75f - 0.12f * static_cast<float>(i)));
            c.textIn(fonts::strong, b, "接受建议", t().text, Align::center);
        }
        cap(380, 476, "点击：像素涟漪从点击处荡开（220 ms）");
        for (int i = 0; i < 5; ++i) {
            const float x = 40 + static_cast<float>(i) * 142;
            const RectF n{x + 20, 516, 70, 12};
            const float k = static_cast<float>(i) / 4;
            c.glow(n, 3, 13 * (1 - k) + 1, t().track(4).base.withAlpha(0.55f * (1 - k)));
            c.box(n, t().track(4).base.lighter(0.7f * (1 - k)), 2.5f);
            dsp::Random rnd(9);
            for (int q = 0; q < 12; ++q) {
                const float vx = rnd.bipolar() * 34, vy = -18 - rnd.unit() * 26, s = (3.4f - 2.2f * k) * (0.6f + 0.4f * rnd.unit());
                c.rect({n.x + 8 + vx * k + rnd.unit() * 8, n.y + vy * k + 34 * k * k, s, s}, t().track(4).base.lighter(0.45f).withAlpha(1 - k));
            }
        }
        cap(380, 544, "音符触发：亮一下，迸出几颗小方块");
    }

    void draw(Canvas& c) override {
        if (page_ == 2) { sheet(c); return; }
        const float w = area().w, h = area().h, g = 6;
        c.rect(area(), t().window);
        topBar(c, w);
        const float y = 56 + g, bottom = h - 22;
        browser(c, {g, y, 232, bottom - y});
        aiPanel(c, {w - g - 316, y, 316, bottom - y});
        const RectF mid{g + 232 + g, y, w - 232 - 316 - 4 * g, bottom - y};
        if (page_ == 0) {
            arrangement(c, {mid.x, mid.y, mid.w, 38 + 34 + 8 * 46 + 6});
            pianoRoll(c, {mid.x, mid.y + 38 + 34 + 8 * 46 + 12, mid.w, mid.h - (38 + 34 + 8 * 46 + 12)});
        } else {
            steps(c, {mid.x, mid.y, mid.w, 330});
            mixer(c, {mid.x, mid.y + 336, mid.w, mid.h - 336});
        }
        c.text(fonts::small, 14, h - 7, "8 轨 · 24 片段 · 3:02", t().textFaint);
        c.text(fonts::small, w - 12, h - 7, "ASIO 48 kHz · 5.3 ms      MIDI 键盘已连接      MCP 127.0.0.1:8737      已自动保存", t().textFaint, Align::right);
    }
};

}  // namespace

std::unique_ptr<View> createConcept(UiContext& ui, int page) { return std::make_unique<Concept>(ui, page); }

}  // namespace bitlody::ui
