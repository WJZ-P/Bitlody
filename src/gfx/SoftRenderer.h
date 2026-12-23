#pragma once
// Reference renderer on the CPU. Used for screenshots, tests, headless mode, and as a fallback on
// machines without a usable OpenGL driver (remote desktop, virtual machines).
#include "gfx/Atlas.h"
#include "gfx/DrawList.h"
#include "gfx/Image.h"

namespace bitlody::gfx {

Image renderToImage(const DrawList& list, const Atlas& atlas);

}  // namespace bitlody::gfx
