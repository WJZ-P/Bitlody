#include "gfx/Canvas.h"
#include "gfx/Image.h"

#include "BitlodyAssets.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>
#include <tuple>

namespace bitlody::gfx {

namespace {

std::string_view asset(std::string_view fileName) {
    for (int i = 0; i < bitlody_assets::namedResourceListSize; ++i)
        if (fileName == bitlody_assets::originalFilenames[i]) {
            int size = 0;
            const char* data = bitlody_assets::getNamedResource(bitlody_assets::namedResourceList[i], size);
            return {data, static_cast<std::size_t>(size)};
        }
    return {};
}

bool endsWith(std::string_view s, std::string_view suffix) { return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix; }

}  // namespace

Resources::Resources() : text(atlas, asset("ui-regular.ttz"), asset("ui-bold.ttz")), icons(atlas), sprites(atlas) {
    for (int i = 0; i < bitlody_assets::namedResourceListSize; ++i) {
        const std::string_view name = bitlody_assets::originalFilenames[i];
        if (endsWith(name, ".icons")) icons.addText(asset(name));
        if (endsWith(name, ".sprites"))
            if (auto e = sprites.addText(name, asset(name)); !e.empty()) errors.push_back(std::move(e));
        if (!name.starts_with("icon-") || !endsWith(name, ".png")) continue;
        const Image logo = decodePng(asset(name));
        const auto region = atlas.allocate(logo.width, logo.height);
        if (!region || logo.width != logo.height) {
            errors.push_back("Cannot load the Bitlody icon: " + std::string(name));
            continue;
        }
        atlas.write(*region, logo.pixels.data());
        brandIcons.push_back(*region);
    }
    std::sort(brandIcons.begin(), brandIcons.end(), [](AtlasRegion a, AtlasRegion b) { return a.w < b.w; });
    if (brandIcons.empty()) errors.emplace_back("Missing Bitlody icons.");
}

Canvas::Canvas(DrawList& target, Resources& resources) : list_(target), res_(resources), clip_{0, 0, target.width, target.height} {}

// ------------------------------------------------------------------------------------------ state
void Canvas::pushOffset(float dx, float dy) {
    offsets_.emplace_back(ox_, oy_);
    ox_ += dx;
    oy_ += dy;
}
void Canvas::popOffset() {
    std::tie(ox_, oy_) = offsets_.back();
    offsets_.pop_back();
}
void Canvas::pushClip(RectF r) {
    clips_.push_back(clip_);
    const float s = list_.scale;
    clip_.x0 = std::max(clip_.x0, static_cast<int>(std::lround((ox_ + r.x) * s)));
    clip_.y0 = std::max(clip_.y0, static_cast<int>(std::lround((oy_ + r.y) * s)));
    clip_.x1 = std::max(clip_.x0, std::min(clip_.x1, static_cast<int>(std::lround((ox_ + r.right()) * s))));
    clip_.y1 = std::max(clip_.y0, std::min(clip_.y1, static_cast<int>(std::lround((oy_ + r.bottom()) * s))));
}
void Canvas::popClip() {
    clip_ = clips_.back();
    clips_.pop_back();
}
void Canvas::pushAlpha(float f) {
    alphas_.push_back(alpha_);
    alpha_ *= std::clamp(f, 0.0f, 1.0f);
}
void Canvas::popAlpha() {
    alpha_ = alphas_.back();
    alphas_.pop_back();
}
RectF Canvas::clip() const noexcept {
    const float s = list_.scale;
    return {static_cast<float>(clip_.x0) / s - ox_, static_cast<float>(clip_.y0) / s - oy_, static_cast<float>(clip_.x1 - clip_.x0) / s, static_cast<float>(clip_.y1 - clip_.y0) / s};
}
bool Canvas::isVisible(RectF r) const noexcept {
    const auto c = clip();
    return r.x < c.right() && r.y < c.bottom() && r.right() > c.x && r.bottom() > c.y;
}

// ----------------------------------------------------------------------------------------- shapes
// pad: how far (physical pixels) the shape reaches beyond r, for culling only.
Quad* Canvas::add(RectF r, QuadMode mode, Color c0, float pad, bool snap) {
    const float s = list_.scale;
    float x0 = (ox_ + r.x) * s, y0 = (oy_ + r.y) * s, x1 = (ox_ + r.right()) * s, y1 = (oy_ + r.bottom()) * s;
    if (snap) {
        x0 = std::round(x0); y0 = std::round(y0); x1 = std::round(x1); y1 = std::round(y1);
        // Thin things must not vanish between two pixels.
        if (r.w > 0 && x1 <= x0) x1 = x0 + 1;
        if (r.h > 0 && y1 <= y0) y1 = y0 + 1;
    }
    if (alpha_ <= 0.0f || x1 < x0 || y1 < y0 || x0 - pad >= static_cast<float>(clip_.x1) || y0 - pad >= static_cast<float>(clip_.y1) || x1 + pad <= static_cast<float>(clip_.x0) || y1 + pad <= static_cast<float>(clip_.y0))
        return nullptr;
    Quad& q = list_.quads.emplace_back();
    q.x = x0; q.y = y0; q.w = x1 - x0; q.h = y1 - y0;
    q.clip[0] = static_cast<std::int16_t>(clip_.x0);
    q.clip[1] = static_cast<std::int16_t>(clip_.y0);
    q.clip[2] = static_cast<std::int16_t>(clip_.x1);
    q.clip[3] = static_cast<std::int16_t>(clip_.y1);
    q.c0 = shaded(c0).packed();
    q.mode = static_cast<std::uint8_t>(mode);
    q.flags = additive_ ? additive : 0;
    q.dissolve = dissolve_;
    return &q;
}

void Canvas::rect(RectF r, Color c) {
    if (c.visible() && !r.empty()) add(r, QuadMode::box, c, 1, snap_);
}

void Canvas::box(RectF r, Color fill, float radius) {
    if (!fill.visible() || r.empty()) return;
    if (auto* q = add(r, QuadMode::box, fill, 1, snap_)) {
        q->p0 = radius * list_.scale;
        q->a = allCorners;
    }
}

void Canvas::box(RectF r, const BoxStyle& st) {
    if (r.empty()) return;
    if (st.shadow.visible()) shadow(r.moved(0, st.shadowY), st.radius, st.shadowBlur, st.shadow);
    if (auto* q = add(r, QuadMode::box, st.fill, 1, snap_)) {
        q->p0 = st.radius * list_.scale;
        q->a = st.corners;
        if (st.fillBottom.visible()) {
            q->c1 = shaded(st.fillBottom).packed();
            q->b = 1;
        }
        if (st.border.visible()) {
            q->c2 = shaded(st.border).packed();
            q->p1 = std::max(1.0f, std::round(st.borderWidth * list_.scale));
        }
    }
    if (st.highlight.visible()) {
        const float in = std::max(st.radius, 1.0f), bw = st.border.visible() ? std::max(hairline(), st.borderWidth) : 0.0f;
        if (r.w > 2 * in + 2) rect({r.x + in, r.y + bw, r.w - 2 * in, hairline()}, st.highlight);
    }
}

void Canvas::outline(RectF r, Color c, float radius, float width) {
    if (!c.visible() || r.empty()) return;
    if (auto* q = add(r, QuadMode::box, Color(0, 0, 0, 0), 1, snap_)) {
        q->c2 = shaded(c).packed();
        q->p0 = radius * list_.scale;
        q->p1 = std::max(1.0f, width * list_.scale);
        q->a = allCorners;
    }
}

void Canvas::gradient(RectF r, Color from, Color to, bool horizontal) {
    if (r.empty()) return;
    if (auto* q = add(r, QuadMode::box, from, 1, snap_)) {
        q->c1 = shaded(to).packed();
        q->b = horizontal ? 2 : 1;
    }
}

void Canvas::shadow(RectF r, float radius, float blur, Color c) {
    if (!c.visible() || r.empty() || blur <= 0) return;
    if (auto* q = add(r, QuadMode::shadow, c, blur * list_.scale + 1, false)) {
        q->p0 = radius * list_.scale;
        q->p1 = blur * list_.scale;
    }
}

void Canvas::glow(RectF r, float radius, float spread, Color c) {
    if (!c.visible() || spread <= 0) return;
    if (auto* q = add(r, QuadMode::shadow, c, spread * list_.scale + 1, false)) {
        q->p0 = radius * list_.scale;
        q->p1 = spread * list_.scale;
        q->flags |= additive;
    }
}

void Canvas::circle(float cx, float cy, float radius, Color fill, Color border, float borderWidth) {
    circle(cx, cy, radius, fill, Color(0, 0, 0, 0), border, borderWidth);
}

void Canvas::circle(float cx, float cy, float radius, Color top, Color bottom, Color border, float borderWidth) {
    if (radius <= 0) return;
    if (auto* q = add({cx - radius, cy - radius, radius * 2, radius * 2}, QuadMode::box, top, 1, false)) {
        q->p0 = radius * list_.scale;
        q->a = allCorners;
        if (bottom.visible()) {
            q->c1 = shaded(bottom).packed();
            q->b = 1;
        }
        if (border.visible()) {
            q->c2 = shaded(border).packed();
            q->p1 = borderWidth * list_.scale;
        }
    }
}

void Canvas::ring(float cx, float cy, float radius, float thickness, float from, float to, Color c) {
    if (!c.visible() || radius <= 0) return;
    if (auto* q = add({cx - radius, cy - radius, radius * 2, radius * 2}, QuadMode::ring, c, 1, false)) {
        constexpr float k = std::numbers::pi_v<float> / 180.0f;
        q->p0 = thickness * list_.scale;
        q->p1 = std::min(from, to) * k;
        q->p2 = std::max(from, to) * k;
    }
}

void Canvas::line(float x0, float y0, float x1, float y1, Color c, float width) {
    if (!c.visible()) return;
    if (x0 == x1 || y0 == y1) {     // straight: crisp when snapping
        const float half = width / 2;
        const RectF r = x0 == x1 ? RectF{x0 - half, std::min(y0, y1), width, std::abs(y1 - y0)} : RectF{std::min(x0, x1), y0 - half, std::abs(x1 - x0), width};
        add(r, QuadMode::box, c, 1, snap_);
        return;
    }
    if (x0 > x1) { std::swap(x0, x1); std::swap(y0, y1); }
    const float pad = width * list_.scale / 2 + 1;
    if (auto* q = add({x0, std::min(y0, y1), x1 - x0, std::abs(y1 - y0)}, QuadMode::line, c, pad, false)) {
        q->p0 = width * list_.scale;
        if (y1 < y0) q->flags |= flipY;
    }
}

void Canvas::polyline(const std::vector<Point>& p, Color c, float width) {
    const float pad = width * list_.scale / 2 + 1;
    for (std::size_t i = 1; i < p.size(); ++i) {
        Point a = p[i - 1], b = p[i];
        if (a.x > b.x) std::swap(a, b);
        if (auto* q = add({a.x, std::min(a.y, b.y), b.x - a.x, std::abs(b.y - a.y)}, QuadMode::line, c, pad, false)) {
            q->p0 = width * list_.scale;
            if (b.y < a.y) q->flags |= flipY;
        }
    }
}

void Canvas::area(const std::vector<Point>& p, float bottom, Color upper, Color lower) {
    if (p.size() < 2) return;
    float highest = bottom;
    for (const auto& v : p) highest = std::min(highest, v.y);
    const float s = list_.scale;
    for (std::size_t i = 1; i < p.size(); ++i) {
        const Point a = p[i - 1], b = p[i];
        if (b.x <= a.x) continue;
        if (auto* q = add({a.x, highest, b.x - a.x, bottom - highest}, QuadMode::area, upper, 1, false)) {
            q->c1 = shaded(lower).packed();
            q->p0 = (a.y - highest) * s;
            q->p1 = (b.y - highest) * s;
            q->p2 = q->p3 = (bottom - highest) * s;
        }
    }
}

void Canvas::trapezoid(float x, float w, float tl, float tr, float bl, float br, Color c) {
    if (!c.visible() || w <= 0) return;
    const float top = std::min(tl, tr), bottom = std::max(bl, br), s = list_.scale;
    if (auto* q = add({x, top, w, bottom - top}, QuadMode::area, c, 1, false)) {
        q->c1 = q->c0;
        q->p0 = (tl - top) * s;
        q->p1 = (tr - top) * s;
        q->p2 = (bl - top) * s;
        q->p3 = (br - top) * s;
    }
}

void Canvas::stripes(RectF r, Color a, Color b, float period, float phase, float radius) {
    if (r.empty()) return;
    if (auto* q = add(r, QuadMode::stripes, a, 1, snap_)) {
        q->c1 = shaded(b).packed();
        q->p0 = std::max(2.0f, period * list_.scale);
        q->p1 = phase * list_.scale;
        q->p2 = radius * list_.scale;
    }
}

void Canvas::ripple(RectF r, float cornerRadius, float cx, float cy, float radius, float width, Color c) {
    if (!c.visible() || r.empty()) return;
    if (auto* q = add(r, QuadMode::ripple, c, 0, snap_)) {
        const float s = list_.scale;
        q->a = static_cast<std::uint8_t>(std::clamp(cornerRadius * s, 0.0f, 255.0f));
        q->p0 = (cx - r.x) * s;
        q->p1 = (cy - r.y) * s;
        q->p2 = radius * s;
        q->p3 = std::max(1.0f, width * s);
    }
}

void Canvas::wipe(RectF r, float progress, Color cover, Wipe style) {
    if (progress >= 1.0f || r.empty()) return;
    if (auto* q = add(r, QuadMode::wipe, cover, 0, snap_)) {
        q->a = static_cast<std::uint8_t>(style);
        q->p0 = std::max(0.0f, progress);
    }
}

// ------------------------------------------------------------------------------------------- text
float Canvas::text(Font font, float x, float baseline, std::string_view given, Color c, Align align) {
    const std::string_view s = verbatim_ ? given : res_.text.shown(given);
    const float width = res_.text.measureAsIs(font, s);
    if (align == Align::center) x -= width / 2;
    else if (align == Align::right) x -= width;
    if (!c.visible()) return width;
    const float k = list_.scale, by = std::round((oy_ + baseline) * k) / k - oy_;
    float pen = (ox_ + x) * k;
    for (std::size_t i = 0; i < s.size();) {
        const std::uint32_t cp = nextCodepoint(s, i);
        const float quarter = std::floor(pen * 4.0f + 0.5f) / 4.0f;     // sub-pixel position in quarters
        const float whole = std::floor(quarter);
        const Glyph& g = res_.text.glyph(font, k, cp, static_cast<int>((quarter - whole) * 4.0f));
        if (g.region.valid())
            if (auto* q = add({(whole + static_cast<float>(g.x)) / k - ox_, by + static_cast<float>(g.y) / k, static_cast<float>(g.region.w) / k, static_cast<float>(g.region.h) / k}, QuadMode::texture, c, 0, true)) {
                q->uv[0] = g.region.x; q->uv[1] = g.region.y; q->uv[2] = g.region.w; q->uv[3] = g.region.h;
                q->w = static_cast<float>(g.region.w);      // exactly one texel per pixel
                q->h = static_cast<float>(g.region.h);
                q->a = 1;
            }
        pen += res_.text.advance(font, cp) * k;
    }
    return width;
}

float Canvas::textIn(Font font, RectF r, std::string_view s, Color c, Align align) {
    const float baseline = r.y + (r.h + TextEngine::capHeight(font)) / 2;
    const float x = align == Align::left ? r.x : align == Align::right ? r.right() : r.x + r.w / 2;
    if (measure(font, s) > r.w) return text(font, x, baseline, res_.text.elide(font, s, r.w, verbatim_), c, align);
    return text(font, x, baseline, s, c, align);
}

float Canvas::textBlock(Font font, RectF r, std::string_view s, Color c, bool measureOnly) {
    const auto lines = res_.text.wrap(font, s, r.w);
    const float lh = TextEngine::lineHeight(font);
    if (!measureOnly)
        for (std::size_t i = 0; i < lines.size(); ++i) text(font, r.x, r.y + lh * static_cast<float>(i) + (lh + TextEngine::capHeight(font)) / 2, lines[i], c);
    return static_cast<float>(lines.size()) * lh;
}

// --------------------------------------------------------------------------------------- pictures
void Canvas::brand(float x, float y, float size, Color tint) {
    if (size <= 0 || !tint.visible() || res_.brandIcons.empty()) return;
    // Choose by physical size. In particular, do not shrink the detailed LED grid to 16 pixels.
    const auto& icons = res_.brandIcons;
    const int px = std::max(1, static_cast<int>(std::lround(size * scale())));
    const auto best = std::min_element(icons.begin(), icons.end(), [px](AtlasRegion a, AtlasRegion b) {
        return std::abs(a.w - px) < std::abs(b.w - px);
    });
    image(*best, {x, y, size, size}, tint, best->w != px);
}

void Canvas::icon(std::string_view name, float x, float y, float size, Color c) {
    if (!c.visible()) return;
    const int px = std::max(1, static_cast<int>(std::lround(size * list_.scale)));
    const auto region = res_.icons.get(name, px);
    if (!region.valid()) return;
    if (auto* q = add({x, y, size, size}, QuadMode::texture, c, 0, true)) {
        q->uv[0] = region.x; q->uv[1] = region.y; q->uv[2] = region.w; q->uv[3] = region.h;
        q->w = q->h = static_cast<float>(px);
        q->a = 1;
    }
}

void Canvas::iconIn(std::string_view name, RectF r, float size, Color c) { icon(name, r.x + (r.w - size) / 2, r.y + (r.h - size) / 2, size, c); }

void Canvas::sprite(std::string_view name, float x, float y, float zoom, Color tint, int frame) {
    const Sprite& s = res_.sprites.get(name);
    if (s.frames.empty()) return;
    const auto i = static_cast<std::size_t>(std::clamp(frame < 0 ? s.frameAt(time) : frame, 0, static_cast<int>(s.frames.size()) - 1));
    image(s.frames[i], {x, y, static_cast<float>(s.w) * zoom, static_cast<float>(s.h) * zoom}, tint, false);
}

void Canvas::image(AtlasRegion region, RectF r, Color tint, bool smooth) {
    if (!region.valid() || r.empty()) return;
    if (auto* q = add(r, QuadMode::texture, tint, 0, snap_)) {
        q->uv[0] = region.x; q->uv[1] = region.y; q->uv[2] = region.w; q->uv[3] = region.h;
        q->b = smooth ? 1 : 0;
    }
}

}  // namespace bitlody::gfx
