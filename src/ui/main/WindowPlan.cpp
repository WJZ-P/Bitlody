#include "ui/main/WindowPlan.h"

#include <algorithm>
#include <cmath>

namespace bitlody::ui {

namespace {

constexpr float kGap = static_cast<float>(metrics::gap);
constexpr float kTabs = static_cast<float>(metrics::dockTabs);
constexpr float kDefaultDockShare = 0.49f, kDefaultDockMax = 560.0f;    // of a huge window the arrangement gets more

float beside(float panel) noexcept { return panel > 0.0f ? panel + kGap : 0.0f; }

// Takes as much as is needed from a panel, down to its minimum. Returns what is still missing.
float squeeze(float& panel, float minimum, float missing) noexcept {
    const float taken = std::clamp(missing, 0.0f, std::max(0.0f, panel - minimum));
    panel -= taken;
    return missing - taken;
}

}  // namespace

int roomBetweenBars(int height) noexcept { return std::max(0, height - metrics::topBar - metrics::gap - metrics::statusBar); }

WindowPlan planWindow(int width, int height, const PanelSizes& wanted) {
    WindowPlan plan;
    const float room = std::max(0.0f, static_cast<float>(width) - 2.0f * kGap);
    float browser = wanted.browserOpen ? std::clamp(wanted.browser, limits::browserMin, limits::browserMax) : 0.0f;
    float ai = wanted.aiOpen ? std::clamp(wanted.ai, limits::aiMin, limits::aiMax) : 0.0f;

    // The panels at the sides give way first. When that is not enough they lie over the middle, the AI panel before
    // the browser, because it is the one that is only looked at from time to time.
    const auto missing = [&] { return limits::middleMin + (plan.browserFloats ? 0.0f : beside(browser)) + (plan.aiFloats ? 0.0f : beside(ai)) - room; };
    if (const float m = missing(); m > 0.0f && squeeze(ai, limits::aiMin, m) > 0.0f && squeeze(browser, limits::browserMin, missing()) > 0.0f) {
        plan.aiFloats = ai > 0.0f;
        if (wanted.browserOpen) browser = std::clamp(wanted.browser, limits::browserMin, limits::browserMax);
        if (missing() > 0.0f && squeeze(browser, limits::browserMin, missing()) > 0.0f) plan.browserFloats = browser > 0.0f;
        if (plan.aiFloats) ai = std::min(std::clamp(wanted.ai, limits::aiMin, limits::aiMax), room);
        if (plan.browserFloats) browser = std::min(std::clamp(wanted.browser, limits::browserMin, limits::browserMax), room);
    }
    plan.browser = static_cast<int>(std::lround(browser));
    plan.ai = static_cast<int>(std::lround(ai));

    const float tall = static_cast<float>(roomBetweenBars(height));
    if (!wanted.dockOpen) {
        plan.dock = static_cast<int>(std::min(kTabs, tall));
        return plan;
    }
    const float most = tall - kGap - limits::arrangementMin;
    plan.dockCovers = wanted.dockFull || most < limits::dockMin;
    const float dock = wanted.dock > 0.0f ? wanted.dock : std::min(kDefaultDockMax, tall * kDefaultDockShare);
    plan.dock = static_cast<int>(std::lround(plan.dockCovers ? tall : std::clamp(dock, limits::dockMin, most)));
    return plan;
}

}  // namespace bitlody::ui
