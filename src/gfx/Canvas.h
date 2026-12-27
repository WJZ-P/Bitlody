#pragma once
// The drawing API of the UI. One unit is one point at 100% scale; coordinates may be fractional.
// Edges of rectangles and boxes snap to whole physical pixels so that they are crisp; switch that off
// with setSnap(false) for things that glide (playhead, meters, dragged items).
#include "gfx/DrawList.h"
#include "gfx/Icons.h"
#include "gfx/Sprites.h"
#include "gfx/Text.h"

#include <string>
#include <string_view>
#include <vector>

namespace bitlody::gfx {

// Fonts, icons, sprites and the atlas they live in. One per program.
struct Resources {
    Resources();                       // loads the embedded assets
    Atlas atlas;
    TextEngine text;
    IconSet icons;
    SpriteSheet sprites;
    std::vector<AtlasRegion> brandIcons;  // pre-rendered note, smallest first
    std::vector<std::string> errors;   // problems found in the assets, normally empty
};

enum class Align { left, center, right };

enum Corner : std::uint8_t { topLeft = 1, topRight = 2, bottomRight = 4, bottomLeft = 8, topCorners = 3, bottomCorners = 12, allCorners = 15 };

// A box with the usual trimmings. Everything is optional except the fill.
struct BoxStyle {
    Color fill;
    Color fillBottom{0, 0, 0, 0};      // visible: vertical gradient fill -> fillBottom
    float radius = 0.0f;
    Color border{0, 0, 0, 0};
    float borderWidth = 1.0f;
    Color highlight{0, 0, 0, 0};       // hairline along the inner top edge, gives a soft raised look
    Color shadow{0, 0, 0, 0};          // blurred shadow below
    float shadowBlur = 8.0f, shadowY = 3.0f;
    std::uint8_t corners = allCorners; // which corners are rounded
};

struct Point { float x = 0, y = 0; };

class Canvas {
public:
    Canvas(DrawList& target, Resources& resources);

    // ---- State. Every push needs a pop; prefer the Scoped helpers below.
    void pushOffset(float dx, float dy);
    void popOffset();
    void pushClip(RectF r);
    void popClip();
    void pushAlpha(float factor);               // multiplies everything drawn until the pop
    void popAlpha();
    void setSnap(bool on) noexcept { snap_ = on; }
    bool verbatim() const noexcept { return verbatim_; }
    void setVerbatim(bool on) noexcept { verbatim_ = on; }      // text() draws exactly what it gets, for text being edited
    void setAdditive(bool on) noexcept { additive_ = on; }
    // Pixel dissolve: everything drawn while this is set loses `amount` (0..1) of its little square cells.
    // Animate it to let something crumble away or assemble.
    void setDissolve(float amount) noexcept { dissolve_ = amount; }

    RectF clip() const noexcept;                // current clip in local coordinates; use it to skip invisible content
    bool isVisible(RectF r) const noexcept;
    double time = 0.0;                          // seconds, for animated content
    float scale() const noexcept { return list_.scale; }
    float hairline() const noexcept { return std::max(1.0f, std::floor(list_.scale)) / list_.scale; }   // thinnest crisp line

    // ---- Shapes
    void rect(RectF r, Color c);
    void box(RectF r, const BoxStyle& style);
    void box(RectF r, Color fill, float radius);
    void outline(RectF r, Color c, float radius = 0.0f, float width = 1.0f);          // border only
    void gradient(RectF r, Color from, Color to, bool horizontal = false);
    void shadow(RectF r, float radius, float blur, Color c);
    void glow(RectF r, float radius, float spread, Color c);                          // additive light around a shape
    void circle(float cx, float cy, float radius, Color fill, Color border = Color(0, 0, 0, 0), float borderWidth = 1.0f);
    void circle(float cx, float cy, float radius, Color top, Color bottom, Color border, float borderWidth);
    void ring(float cx, float cy, float radius, float thickness, float fromDegrees, float toDegrees, Color c);   // 0 = up, clockwise; knobs span -135..135
    void line(float x0, float y0, float x1, float y1, Color c, float width = 1.0f);
    void polyline(const std::vector<Point>& points, Color c, float width = 1.5f);
    void area(const std::vector<Point>& top, float bottom, Color upper, Color lower);  // filled below a curve; upper/lower at the highest point and at `bottom`
    void trapezoid(float x, float w, float topLeft, float topRight, float bottomLeft, float bottomRight, Color c);   // absolute y values; neighbours join without a seam
    void stripes(RectF r, Color a, Color b, float period = 8.0f, float phase = 0.0f, float radius = 0.0f);

    // ---- Pixel-flavoured motion
    void ripple(RectF r, float cornerRadius, float cx, float cy, float radius, float width, Color c);   // click feedback spreading from (cx, cy)
    enum class Wipe : std::uint8_t { leftToRight, topToBottom, random, fromCentre };
    void wipe(RectF r, float progress, Color cover, Wipe style = Wipe::leftToRight);   // reveals what is already drawn: 0 = covered, 1 = gone

    // ---- Text. `y` is the baseline. Returns the width.
    float text(Font font, float x, float baseline, std::string_view utf8, Color c, Align align = Align::left);
    float textIn(Font font, RectF r, std::string_view utf8, Color c, Align align = Align::left);   // vertically centred; elided when wider than r
    float textBlock(Font font, RectF r, std::string_view utf8, Color c, bool measureOnly = false); // wrapped paragraph from the top of r, returns its height
    float measure(Font font, std::string_view utf8) { return verbatim_ ? res_.text.measureAsIs(font, utf8) : res_.text.measure(font, utf8); }

    // ---- Pictures
    void brand(float x, float y, float size, Color tint = Color(255, 255, 255));
    void icon(std::string_view name, float x, float y, float size, Color c);
    void iconIn(std::string_view name, RectF r, float size, Color c);                 // centred
    void sprite(std::string_view name, float x, float y, float zoom = 1.0f, Color tint = Color(255, 255, 255), int frame = -1);   // frame -1: animated by `time`
    void image(AtlasRegion region, RectF r, Color tint = Color(255, 255, 255), bool smooth = true);

    Resources& resources() noexcept { return res_; }

private:
    Quad* add(RectF r, QuadMode mode, Color c0, float pad, bool snap);
    Color shaded(Color c) const noexcept { return alpha_ >= 1.0f ? c : c.fade(alpha_); }
    struct Clip { int x0, y0, x1, y1; };
    DrawList& list_;
    Resources& res_;
    float ox_ = 0, oy_ = 0, alpha_ = 1.0f, dissolve_ = 0.0f;
    bool additive_ = false, snap_ = true;
    bool verbatim_ = false;
    Clip clip_;
    std::vector<std::pair<float, float>> offsets_;
    std::vector<Clip> clips_;
    std::vector<float> alphas_;
};

// Use around file paths, plug-in labels and user names, including elision and measurement.
struct ScopedVerbatim {
    explicit ScopedVerbatim(Canvas& c, bool on = true) : canvas(c), previous(c.verbatim()) { canvas.setVerbatim(on || previous); }
    ~ScopedVerbatim() { canvas.setVerbatim(previous); }
    ScopedVerbatim(const ScopedVerbatim&) = delete;
    ScopedVerbatim& operator=(const ScopedVerbatim&) = delete;
private:
    Canvas& canvas;
    bool previous;
};

struct ScopedOffset {
    ScopedOffset(Canvas& c, float dx, float dy) : c_(c) { c_.pushOffset(dx, dy); }
    ~ScopedOffset() { c_.popOffset(); }
    ScopedOffset(const ScopedOffset&) = delete;
    ScopedOffset& operator=(const ScopedOffset&) = delete;
private:
    Canvas& c_;
};
struct ScopedClip {
    ScopedClip(Canvas& c, RectF r) : c_(c) { c_.pushClip(r); }
    ~ScopedClip() { c_.popClip(); }
    ScopedClip(const ScopedClip&) = delete;
    ScopedClip& operator=(const ScopedClip&) = delete;
private:
    Canvas& c_;
};
struct ScopedAlpha {
    ScopedAlpha(Canvas& c, float a) : c_(c) { c_.pushAlpha(a); }
    ~ScopedAlpha() { c_.popAlpha(); }
    ScopedAlpha(const ScopedAlpha&) = delete;
    ScopedAlpha& operator=(const ScopedAlpha&) = delete;
private:
    Canvas& c_;
};

}  // namespace bitlody::gfx
