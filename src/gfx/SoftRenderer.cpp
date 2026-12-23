#include "gfx/SoftRenderer.h"

#include <array>
#include <cmath>
#include <thread>

namespace bitlody::gfx {

namespace {

struct V2 { float x, y; };
struct Fc { float r, g, b, a; };        // straight alpha, 0..1

Fc unpackF(std::uint32_t v) noexcept {
    constexpr float k = 1.0f / 255.0f;
    return {static_cast<float>(v & 255) * k, static_cast<float>((v >> 8) & 255) * k, static_cast<float>((v >> 16) & 255) * k, static_cast<float>(v >> 24) * k};
}
Fc mix(const Fc& a, const Fc& b, float t) noexcept { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t}; }
float clamp01(float x) noexcept { return std::clamp(x, 0.0f, 1.0f); }
float smooth01(float x) noexcept { x = clamp01(x); return x * x * (3.0f - 2.0f * x); }

float cellHash(int cx, int cy) noexcept {
    std::uint32_t h = static_cast<std::uint32_t>(cx) * 374761393u + static_cast<std::uint32_t>(cy) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return static_cast<float>(h & 0xFFFFu) / 65536.0f;
}

// p relative to the centre, b half size, corners: bits TL TR BR BL.
float roundBox(V2 p, V2 b, float radius, int corners) noexcept {
    const int bit = p.x < 0 ? (p.y < 0 ? 1 : 8) : (p.y < 0 ? 2 : 4);
    const float r = (corners & bit) != 0 ? std::min(radius, std::min(b.x, b.y)) : 0.0f;
    const float qx = std::abs(p.x) - b.x + r, qy = std::abs(p.y) - b.y + r;
    const float ox = std::max(qx, 0.0f), oy = std::max(qy, 0.0f);
    return std::min(std::max(qx, qy), 0.0f) + std::sqrt(ox * ox + oy * oy) - r;
}

struct Painter {
    const Quad& q;
    const DrawList& list;
    const std::uint32_t* texels;
    Fc c0, c1, c2;
    V2 half, centre;

    Painter(const Quad& quad, const DrawList& l, const std::uint32_t* t) noexcept
        : q(quad), list(l), texels(t), c0(unpackF(q.c0)), c1(unpackF(q.c1)), c2(unpackF(q.c2)), half{q.w / 2, q.h / 2}, centre{q.x + q.w / 2, q.y + q.h / 2} {}

    Fc texel(int u, int v) const noexcept {
        u = std::clamp(u, 0, q.uv[2] - 1);
        v = std::clamp(v, 0, q.uv[3] - 1);
        return unpackF(texels[(q.uv[1] + v) * Atlas::kSize + q.uv[0] + u]);
    }

    // Straight-alpha colour at a pixel centre.
    Fc at(float px, float py) const noexcept {
        const V2 p{px - centre.x, py - centre.y};
        switch (static_cast<QuadMode>(q.mode)) {
            case QuadMode::box: {
                const float d = roundBox(p, half, q.p0, q.a);
                const float outer = clamp01(0.5f - d);
                if (outer <= 0) return {0, 0, 0, 0};
                Fc fill = c0;
                if (q.b == 1) fill = mix(c0, c1, clamp01((py - q.y) / q.h));
                else if (q.b == 2) fill = mix(c0, c1, clamp01((px - q.x) / q.w));
                if (q.p1 <= 0) return {fill.r, fill.g, fill.b, fill.a * outer};
                const float inner = clamp01(0.5f - (d + q.p1)), wf = inner * fill.a, wb = (outer - inner) * c2.a, a = wf + wb;
                if (a <= 0) return {0, 0, 0, 0};
                return {(fill.r * wf + c2.r * wb) / a, (fill.g * wf + c2.g * wb) / a, (fill.b * wf + c2.b * wb) / a, a};
            }
            case QuadMode::shadow: return {c0.r, c0.g, c0.b, c0.a * smooth01(0.5f - roundBox(p, half, q.p0, 15) / (2.0f * q.p1))};
            case QuadMode::texture: {
                float u = (px - q.x) / q.w * static_cast<float>(q.uv[2]), v = (py - q.y) / q.h * static_cast<float>(q.uv[3]);
                if (q.flags & flipX) u = static_cast<float>(q.uv[2]) - u;
                if (q.flags & flipY) v = static_cast<float>(q.uv[3]) - v;
                Fc t;
                if (q.b == 1) {
                    u -= 0.5f; v -= 0.5f;
                    const float fu = std::floor(u), fv = std::floor(v);
                    const int iu = static_cast<int>(fu), iv = static_cast<int>(fv);
                    t = mix(mix(texel(iu, iv), texel(iu + 1, iv), u - fu), mix(texel(iu, iv + 1), texel(iu + 1, iv + 1), u - fu), v - fv);
                } else {
                    t = texel(static_cast<int>(std::floor(u)), static_cast<int>(std::floor(v)));
                }
                return q.a == 1 ? Fc{c0.r, c0.g, c0.b, c0.a * t.a} : Fc{t.r * c0.r, t.g * c0.g, t.b * c0.b, t.a * c0.a};
            }
            case QuadMode::ring: {
                const float ra = half.x - q.p0 / 2, mid = (q.p1 + q.p2) / 2, ap = (q.p2 - q.p1) / 2;
                // Rotate so that the arc is symmetric around "up".
                const float cs = std::cos(mid), sn = std::sin(mid), ux = std::abs(p.x * cs + p.y * sn), uy = -(p.y * cs - p.x * sn);
                const float sx = std::sin(ap), sy = std::cos(ap);
                const float d = (sy * ux > sx * uy ? std::hypot(ux - sx * ra, uy - sy * ra) : std::abs(std::hypot(ux, uy) - ra)) - q.p0 / 2;
                return {c0.r, c0.g, c0.b, c0.a * clamp01(0.5f - d)};
            }
            case QuadMode::line: {
                const bool up = (q.flags & flipY) != 0;
                const V2 a{q.x, up ? q.y + q.h : q.y}, e{q.w, up ? -q.h : q.h};
                const float wx = px - a.x, wy = py - a.y, len2 = e.x * e.x + e.y * e.y, t = len2 > 0 ? clamp01((wx * e.x + wy * e.y) / len2) : 0.0f;
                const float d = std::hypot(wx - e.x * t, wy - e.y * t) - q.p0 / 2;
                return {c0.r, c0.g, c0.b, c0.a * clamp01(0.5f - d)};
            }
            case QuadMode::area: {
                if (px < q.x || px >= q.x + q.w) return {0, 0, 0, 0};
                const float t = (px - q.x) / q.w, y = py - q.y;
                const float m0 = (q.p1 - q.p0) / q.w, m1 = (q.p3 - q.p2) / q.w;
                const float dTop = (y - (q.p0 + (q.p1 - q.p0) * t)) / std::sqrt(1 + m0 * m0), dBottom = ((q.p2 + (q.p3 - q.p2) * t) - y) / std::sqrt(1 + m1 * m1);
                Fc c = mix(c0, c1, q.h > 0 ? clamp01(y / q.h) : 0.0f);
                c.a *= clamp01(clamp01(dTop + 0.5f) + clamp01(dBottom + 0.5f) - 1.0f);
                return c;
            }
            case QuadMode::stripes: {
                const float cover = clamp01(0.5f - roundBox(p, half, q.p2, 15));
                const float s = ((px - q.x) + (py - q.y) + q.p1) / q.p0, f = std::abs(s - std::floor(s) - 0.5f) * q.p0 * 0.70710678f;   // distance to the middle of a stripe
                Fc c = mix(c0, c1, clamp01(f - q.p0 * 0.17677670f + 0.5f));
                c.a *= cover;
                return c;
            }
            case QuadMode::ripple: {
                const float cover = clamp01(0.5f - roundBox(p, half, static_cast<float>(q.a), 15)), cell = list.cell;
                const int cx = static_cast<int>(std::floor((px - q.x) / cell)), cy = static_cast<int>(std::floor((py - q.y) / cell));
                const float d = std::hypot((static_cast<float>(cx) + 0.5f) * cell - q.p0, (static_cast<float>(cy) + 0.5f) * cell - q.p1);
                const float v = d > q.p2 ? 0.0f : clamp01(1.0f - (q.p2 - d) / q.p3);
                return {c0.r, c0.g, c0.b, cellHash(cx, cy) < v ? c0.a * cover * (0.35f + 0.65f * v) : 0.0f};
            }
            case QuadMode::wipe: {
                const float cell = list.cell;
                const int cx = static_cast<int>(std::floor((px - q.x) / cell)), cy = static_cast<int>(std::floor((py - q.y) / cell));
                const float nx = std::max(1.0f, q.w / cell), ny = std::max(1.0f, q.h / cell);
                float t = 0;
                if (q.a == 0) t = (static_cast<float>(cx) + 0.5f) / nx;
                else if (q.a == 1) t = (static_cast<float>(cy) + 0.5f) / ny;
                else if (q.a == 3) t = std::hypot((static_cast<float>(cx) + 0.5f) / nx - 0.5f, (static_cast<float>(cy) + 0.5f) / ny - 0.5f) * 1.41421356f;
                const float h = cellHash(cx, cy);
                const float leavesAt = q.a == 2 ? h : t * 0.7f + h * 0.3f;
                return {c0.r, c0.g, c0.b, q.p0 > leavesAt ? 0.0f : c0.a};
            }
        }
        return {0, 0, 0, 0};
    }

    float pad() const noexcept {
        switch (static_cast<QuadMode>(q.mode)) {
            case QuadMode::shadow: return q.p1 + 1;
            case QuadMode::line: return q.p0 / 2 + 1;
            case QuadMode::texture: case QuadMode::ripple: case QuadMode::wipe: return 0;
            default: return 1;
        }
    }
};

}  // namespace

Image renderToImage(const DrawList& list, const Atlas& atlas) {
    Image out(list.width, list.height, list.background.withAlpha(1.0f).packed());
    if (list.width <= 0 || list.height <= 0) return out;
    const std::uint32_t* const texels = atlas.pixels();

    // Horizontal bands on several threads; every band runs through the list in order.
    const auto renderBand = [&](int bandTop, int bandBottom) {
        for (const auto& q : list.quads) {
            const Painter painter(q, list, texels);
            const float pad = painter.pad();
            const int x0 = std::max({static_cast<int>(std::floor(q.x - pad)), static_cast<int>(q.clip[0]), 0}), y0 = std::max({static_cast<int>(std::floor(q.y - pad)), static_cast<int>(q.clip[1]), bandTop});
            const int x1 = std::min({static_cast<int>(std::ceil(q.x + q.w + pad)), static_cast<int>(q.clip[2]), list.width}), y1 = std::min({static_cast<int>(std::ceil(q.y + q.h + pad)), static_cast<int>(q.clip[3]), bandBottom});
            const bool add = (q.flags & additive) != 0;
            const bool plain = q.mode == static_cast<std::uint8_t>(QuadMode::box) && q.p0 <= 0 && q.p1 <= 0 && q.b == 0 && !add && q.dissolve <= 0 && (q.c0 >> 24) == 255 && q.x == std::floor(q.x) && q.y == std::floor(q.y) && q.w == std::floor(q.w) && q.h == std::floor(q.h);
            for (int y = y0; y < y1; ++y) {
                if (plain) {
                    if (static_cast<float>(y) < q.y || static_cast<float>(y) >= q.y + q.h) continue;
                    const int a = std::max(x0, static_cast<int>(q.x)), b = std::min(x1, static_cast<int>(q.x + q.w));
                    if (b > a) std::fill_n(&out.at(a, y), b - a, q.c0);
                    continue;
                }
                for (int x = x0; x < x1; ++x) {
                    if (q.dissolve > 0 && cellHash(static_cast<int>(static_cast<float>(x) / list.cell), static_cast<int>(static_cast<float>(y) / list.cell)) < q.dissolve) continue;
                    const Fc c = painter.at(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
                    if (c.a <= 0) continue;
                    auto& dst = out.at(x, y);
                    const Fc d = unpackF(dst);
                    const float keep = add ? 1.0f : 1.0f - c.a;
                    const auto ch = [&](float s, float o) { return static_cast<int>(clamp01(s * c.a + o * keep) * 255.0f + 0.5f); };
                    dst = Color(ch(c.r, d.r), ch(c.g, d.g), ch(c.b, d.b)).packed();
                }
            }
        }
    };

    const int threads = std::clamp(static_cast<int>(std::thread::hardware_concurrency()) - 2, 1, 8);
    if (threads == 1 || list.height < 64) {
        renderBand(0, list.height);
        return out;
    }
    std::vector<std::thread> pool;
    for (int i = 0; i < threads; ++i) pool.emplace_back(renderBand, list.height * i / threads, list.height * (i + 1) / threads);
    for (auto& t : pool) t.join();
    return out;
}

}  // namespace bitlody::gfx
