// The bar in windows of every width.
#include "ui/Panels.h"
#include "ui/topbar/Layout.h"

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <vector>

using namespace bitlody::ui;
using namespace bitlody::ui::topbar;

namespace {

constexpr Part kAll[] = {Part::logo, Part::menus, Part::undo, Part::redo, Part::history, Part::hint, Part::stop, Part::play, Part::record, Part::loop, Part::metronome, Part::follow, Part::typing,
                         Part::display, Part::soloLamp, Part::muteLamp, Part::sound, Part::master, Part::exporter, Part::browser, Part::dock, Part::mixer, Part::ai};

}  // namespace

TEST_CASE("nothing overlaps and nothing leaves the bar, however wide the window is") {
    // Chinese titles are narrower than English ones. With the interface enlarged the window has fewer units than its
    // minimum says.
    for (const Measures measures : {Measures{150, 6, 74}, Measures{186, 6, 82}})
        for (int width = 640; width <= 3840; ++width) {
            const Layout layout = layOut(width, metrics::topBar, measures);
            const juce::Rectangle<int> bar(0, 0, width, metrics::topBar);
            std::vector<juce::Rectangle<int>> places;
            for (const Part part : kAll)
                if (layout.has(part)) places.push_back(layout[part]);
            for (std::size_t i = 0; i < places.size(); ++i) {
                if (!bar.contains(places[i])) FAIL("part " << i << " leaves the bar at " << width << ": " << places[i].toString().toStdString());
                for (std::size_t k = 0; k < i; ++k)
                    if (places[i].intersects(places[k])) FAIL("at " << width << ": " << places[i].toString().toStdString() << " and " << places[k].toString().toStdString());
            }
        }
}

TEST_CASE("what is needed all the time is there in the narrowest window, and everything in a usual one") {
    const Measures english{186, 6, 82};
    const Layout narrow = layOut(metrics::minWidth, metrics::topBar, english);
    for (const Part part : {Part::logo, Part::menus, Part::hint, Part::stop, Part::play, Part::record, Part::loop, Part::metronome, Part::display, Part::undo, Part::exporter, Part::browser, Part::dock, Part::ai}) CHECK(narrow.has(part));
    CHECK(narrow[Part::hint].getWidth() >= 220);

    const Layout usual = layOut(1720, metrics::topBar, english);
    for (const Part part : kAll) CHECK(usual.has(part));
    CHECK(usual.exportText);
    CHECK(usual.secondPosition);
}

TEST_CASE("a wider window never has less in it, and the least important goes first") {
    const Measures measures{186, 6, 82};
    Layout before = layOut(700, metrics::topBar, measures);
    for (int width = 701; width <= 2400; ++width) {
        const Layout layout = layOut(width, metrics::topBar, measures);
        for (const Part part : kAll)
            if (before.has(part) && !layout.has(part)) FAIL("part " << static_cast<int>(part) << " vanishes at " << width);
        // Undo is easier to do without than the play button, the mixer switch than the display.
        CHECK((layout.has(Part::play) && layout.has(Part::display)));
        if (layout.has(Part::history)) CHECK(layout.has(Part::undo));
        if (layout.has(Part::follow)) CHECK(layout.has(Part::typing));
        if (layout.has(Part::typing)) CHECK(layout.has(Part::metronome));
        before = layout;
    }
}

TEST_CASE("the bar is centred around its middle at any height") {
    for (const int height : {48, 56, 78}) {
        const Layout layout = layOut(1600, height, Measures{});
        CHECK(layout[Part::play].getCentreY() == height / 2);
        CHECK(layout[Part::display].getCentreY() == height / 2);
        CHECK(layout[Part::hint].getBottom() <= height);
        CHECK(layout[Part::menus].getY() >= 0);
    }
}
