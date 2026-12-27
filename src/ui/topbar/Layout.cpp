#include "ui/topbar/Layout.h"

#include <algorithm>
#include <initializer_list>
#include <utility>

namespace bitlody::ui::topbar {

namespace {

constexpr int kEdge = 12, kGap = 10;
constexpr int kLogoLeft = 5, kMenusLeft = 41;                // the text of the first title begins 7 units further
constexpr int kButton = 30, kPlay = 36, kSmall = 24;
constexpr int kDisplay = 40;                                // height of everything that is a display

// What is given up, in this order.
enum Step { exportText, follow, typing, secondPosition, sound, roomy, history, lamps, master, mixer, undo, ai, dock, metronome, browser, exporter, signature, steps };

struct Choice {
    int given = 0;                                          // how many steps
    int hint = 292, sound = 0, master = 0;                  // widths, once it is known what there is
    bool keeps(Step step) const noexcept { return given <= step; }
};

// Places everything and returns how wide that is, with nothing between the left and the right part.
int build(Layout& out, const Choice& choice, const Measures& m, int width, int height) {
    out = {};
    const auto put = [&](Part part, int x, int y, int w, int h) { out.places[static_cast<std::size_t>(part)] = {x, y, w, h}; };
    const bool roomy = choice.keeps(Step::roomy);
    const int middle = height / 2, menuRow = middle - 23, hintRow = middle + 2, displayTop = middle - kDisplay / 2, buttonTop = middle - kButton / 2;

    // ---- Menus above, the hint line below, as in FL Studio
    put(Part::logo, kLogoLeft, middle - 20, kMenusLeft - kLogoLeft - 1, 40);
    out.menuGap = roomy ? 15 : 10;
    const int menus = m.menuText + m.menuTitles * out.menuGap;
    put(Part::menus, kMenusLeft, menuRow, menus, kSmall);
    int left = kMenusLeft + menus + 4;
    for (const auto& [part, step] : {std::pair<Part, Step>{Part::undo, Step::undo}, std::pair<Part, Step>{Part::redo, Step::undo}, std::pair<Part, Step>{Part::history, Step::history}})
        if (choice.keeps(step)) {
            put(part, left, menuRow, kSmall, kSmall);
            left += kSmall;
        }
    left = std::max(left, kMenusLeft + choice.hint);
    put(Part::hint, kMenusLeft, hintRow, left - kMenusLeft, 19);
    // The buttons for undo stay at the right end when the hint line is longer.
    int right = left;
    for (const Part part : {Part::history, Part::redo, Part::undo})
        if (auto& r = out.places[static_cast<std::size_t>(part)]; !r.isEmpty()) r.setX(right -= kSmall);

    // ---- Transport
    int x = left + (roomy ? 16 : 10);
    const int between = roomy ? 8 : 6;
    put(Part::stop, x, buttonTop, kButton, kButton);
    x += kButton + between;
    put(Part::play, x, middle - kPlay / 2, kPlay, kPlay);
    x += kPlay + between;
    put(Part::record, x, buttonTop, kButton, kButton);
    x += kButton + between + 3;
    put(Part::loop, x, buttonTop, kButton, kButton);
    x += kButton;
    for (const auto& [part, step] : {std::pair<Part, Step>{Part::metronome, Step::metronome}, std::pair<Part, Step>{Part::follow, Step::follow}, std::pair<Part, Step>{Part::typing, Step::typing}})
        if (choice.keeps(step)) {
            put(part, x + 4, buttonTop, kButton, kButton);
            x += kButton + 4;
        }

    // ---- Displays
    x += roomy ? 14 : 8;
    out.secondPosition = choice.keeps(Step::secondPosition);
    if (!roomy) {
        out.positionWidth -= 4;
        out.tempoWidth -= 8;
        out.meterWidth -= 6;
        out.keyWidth -= 6;
    }
    if (!choice.keeps(Step::signature)) out.meterWidth = out.keyWidth = 0;
    const int display = 14 + out.positionWidth + (out.secondPosition ? out.clockWidth : 0) + out.tempoWidth + out.meterWidth + out.keyWidth;
    put(Part::display, x, displayTop, display, kDisplay);
    x += display;
    if (choice.keeps(Step::lamps)) {
        put(Part::soloLamp, x + 6, middle - 20, 22, 20);
        put(Part::muteLamp, x + 6, middle, 22, 20);
        x += 6 + 22 - 4;
    }
    if (choice.keeps(Step::sound)) {
        put(Part::sound, x + kGap, displayTop, choice.sound, kDisplay);
        x += kGap + choice.sound;
    }
    if (choice.keeps(Step::master)) {
        put(Part::master, x + kGap, displayTop, choice.master, kDisplay);
        x += kGap + choice.master;
    }

    // ---- The right end, from right to left
    int end = width - kEdge;
    for (const auto& [part, step] : {std::pair<Part, Step>{Part::ai, Step::ai}, std::pair<Part, Step>{Part::mixer, Step::mixer}, std::pair<Part, Step>{Part::dock, Step::dock}, std::pair<Part, Step>{Part::browser, Step::browser}})
        if (choice.keeps(step)) {
            end -= 28;
            put(part, end, buttonTop, 28, kButton);
            end -= 4;
        }
    out.exportText = choice.keeps(Step::exportText);
    if (choice.keeps(Step::exporter)) {
        const int exporter = out.exportText ? m.exportText : kButton;
        end -= 6 + exporter;
        put(Part::exporter, end, buttonTop, exporter, kButton);
    }
    return x + kGap + (width - end);
}

}  // namespace

Layout layOut(int width, int height, const Measures& measures) {
    constexpr int kLeastSound = 92, kLeastMaster = 112, kLeastHint = 226;
    Layout out;
    Choice choice;
    choice.sound = kLeastSound;
    choice.master = kLeastMaster;
    choice.hint = kLeastHint;
    for (choice.given = 0; choice.given < Step::steps && build(out, choice, measures, width, height) > width; ++choice.given) {}

    // Share out what is left: first everything gets its usual width, then the hint line and the displays grow.
    int spare = width - build(out, choice, measures, width, height);
    const auto grow = [&spare](int& size, int to) {
        const int by = std::clamp(to - size, 0, std::max(0, spare));
        size += by;
        spare -= by;
    };
    choice.hint = std::max(kLeastHint, out[Part::hint].getWidth());         // the menus may be wider anyway
    grow(choice.master, 168);
    grow(choice.hint, 292);
    if (choice.keeps(Step::sound)) grow(choice.sound, 128);
    grow(choice.hint, std::min(460, choice.hint + spare / 2));
    if (choice.keeps(Step::sound)) grow(choice.sound, std::min(200, choice.sound + spare / 2));
    grow(choice.master, std::min(240, choice.master + spare / 2));
    build(out, choice, measures, width, height);
    return out;
}

}  // namespace bitlody::ui::topbar
