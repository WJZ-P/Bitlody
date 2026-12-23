#pragma once
// The surfaces that controls are made of. Panels use them too when they draw things that are not
// controls, so that everything looks like one piece.
#include "gfx/Canvas.h"
#include "ui/Theme.h"

namespace bitlody::ui::paint {

using gfx::Canvas;
using gfx::RectF;

// Corner radius for something of this height: 4, 5 or 6 units with the default theme.
float radius(const Theme& theme, float height) noexcept;

// Raised face with a soft gradient, a lit upper edge and a shadow, in the colour `base`. hover (0..1) lifts
// it, press (0..1, may overshoot below 0) sinks it. Returns the face as drawn: it shrinks while pressed.
// gliding: the edges move smoothly instead of from pixel to pixel; for things on their way.
RectF raised(Canvas& c, const Theme& theme, RectF r, Color base, float radius, float hover = 0.0f, float press = 0.0f, bool gliding = false);
// The same as a disc, for play, record and send. lit (0..1) makes it shine in its own colour. Returns the radius as drawn.
float raisedDisc(Canvas& c, const Theme& theme, float x, float y, float radius, Color base, float lit, float hover = 0.0f, float press = 0.0f);
// Base colour for raised(): neutral when `on` is 0, `tint` when it is 1.
Color face(const Theme& theme, Color tint, float on, float hover, float press) noexcept;

// Sunken surface: text fields, lists, the groove of a slider.
void inset(Canvas& c, const Theme& theme, RectF r, float radius, float hover = 0.0f);

// The groove in which a value moves: rings of knobs, tracks of faders and sliders.
Color groove(const Theme& theme) noexcept;

// Background of plots, and the colour of the scales on it. With light themes plots are light, too: lines in
// theme colours read well there. Only the LCD, which has inks of its own, is dark in every theme.
Color screen(const Theme& theme) noexcept;
Color screenInk(const Theme& theme) noexcept;
// Plain digits on the LCD, where `text` would be dark on dark with a light theme. Theme::lcdText is the coloured ink.
Color lcdInk(const Theme& theme) noexcept;

// Where something scrolls: its content fades into the background at the edges behind which there is more.
// before, after: how far it goes on beyond the upper and the lower edge, in units.
void fadeEdges(Canvas& c, RectF r, Color background, double before, double after);

// Round white grip of sliders and switches with its shadow.
void grip(Canvas& c, const Theme& theme, float x, float y, float radius);
Color gripColor(const Theme& theme) noexcept;

// Text or icon colour that reads well on a bright fill such as the accent or a track colour.
Color onFill(const Theme& theme, Color fill) noexcept;

// Small light with a glow, 0 = off .. 1 = on.
void led(Canvas& c, const Theme& theme, float x, float y, float radius, Color color, float on);

}  // namespace bitlody::ui::paint
