#pragma once
// Build servers are slow and share their processors, so that a timer may come late and a frame may take several
// times as long as anywhere else. They set BITLODY_TEST_SLOWNESS=<factor>; everywhere else the factor is 1 and
// the limits are the real ones. Multiply time limits and pauses with it, never anything else.
#include <algorithm>
#include <cstdlib>

namespace bitlody::testing {

inline double slowness() {
    static const double factor = [] {
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
        const char* text = std::getenv("BITLODY_TEST_SLOWNESS");
#ifdef _MSC_VER
#pragma warning(pop)
#endif
        return text != nullptr ? std::clamp(std::atof(text), 1.0, 50.0) : 1.0;
    }();
    return factor;
}

// The most allocations of a frame. The strings of Microsoft's library keep 15 characters without one, those of the
// others 22, and names of parts are often in between.
constexpr int allocations(int most) {
#ifdef _MSC_VER
    return most * 5 / 2;
#else
    return most;
#endif
}

}  // namespace bitlody::testing
