#pragma once
// What the UI hands to a renderer: a flat list of quads in painting order, one instance each.
// Coordinates are physical pixels. Shapes are signed distance fields evaluated per pixel, so edges
// are smooth at any size and any display scale.
#include "gfx/Geometry.h"

#include <cstdint>
#include <vector>

namespace bitlody::gfx {

// SoftRenderer.cpp and the shader in GLRenderer.cpp implement the same formulas; keep them in sync
// (`Bitlody --gl-check` and tests/gfx compare them).
enum class QuadMode : std::uint8_t {
    box = 0,        // rounded rectangle. c0 -> c1 gradient (b: 0 none, 1 down, 2 right), border c2. p0 radius, p1 border width, a: rounded corners (bits TL TR BR BL)
    shadow = 1,     // soft rounded rectangle in c0. p0 radius, p1 blur
    texture = 2,    // atlas region. a = 1: only its alpha is used, coloured c0; otherwise texel * c0. b = 1: smooth scaling
    ring = 3,       // arc with round ends in c0. p0 thickness, p1..p2 angles in radians, 0 = up, clockwise
    line = 4,       // from top-left to bottom-right (flipY: bottom-left to top-right) with round ends in c0. p0 thickness
    area = 5,       // between a top edge going from p0 to p1 and a bottom edge from p2 to p3 (offsets from y), gradient c0 -> c1 over the height
    stripes = 6,    // diagonal stripes c0/c1. p0 period, p1 phase, p2 corner radius
    // Pixel-flavoured motion effects. They work on square cells of DrawList::cell pixels.
    ripple = 7,     // ring of square cells spreading from (p0, p1) with radius p2 and width p3, inside a rounded box of radius a
    wipe = 8        // covers the quad with c0, cells vanish as p0 goes from 0 to 1. a: 0 left to right, 1 top to bottom, 2 random, 3 from the centre
};

enum QuadFlags : std::uint8_t {
    additive = 1,   // adds light instead of covering
    flipX = 2,
    flipY = 4
};

struct Quad {
    float x, y, w, h;
    std::int16_t clip[4];           // x0, y0, x1, y1
    std::uint16_t uv[4];            // atlas x, y, w, h
    std::uint32_t c0, c1, c2;       // Color::packed()
    std::uint8_t mode, a, b, flags;
    float p0, p1, p2, p3;
    float dissolve;                 // 0..1: this fraction of the cells is missing (pixel dissolve)
};
static_assert(sizeof(Quad) == 68, "layout is shared with the vertex format");

struct DrawList {
    int width = 0, height = 0;      // physical size of the target
    float scale = 2.0f;             // physical pixels per unit
    float cell = 6.0f;              // physical size of the cells of the pixel effects
    Color background{0, 0, 0};
    std::vector<Quad> quads;

    void reset(int w, int h, float s, Color bg) {
        width = w; height = h; scale = s; background = bg;
        cell = std::max(2.0f, std::round(3.0f * s));
        quads.clear();
    }
};

}  // namespace bitlody::gfx
