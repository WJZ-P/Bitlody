// The theme files: complete, distinct, and readable. "Contrast" is the ratio of WCAG 2: at least 4.5 for normal text,
// at least 3 for faint labels, icons and marks.
#include "ui/Theme.h"
#include "ui/controls/Paint.h"
#include "ui/overlay/Floating.h"

#include <juce_core/juce_core.h>

#include <catch_amalgamated.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <set>
#include <string>
#include <vector>

using namespace bitlody;
using namespace bitlody::ui;

namespace {

double luminance(Color c) {
    const auto linear = [](std::uint8_t v) {
        const double x = v / 255.0;
        return x <= 0.04045 ? x / 12.92 : std::pow((x + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(c.r) + 0.7152 * linear(c.g) + 0.0722 * linear(c.b);
}

double contrast(Color a, Color b) {
    const double x = luminance(a), y = luminance(b);
    return (std::max(x, y) + 0.05) / (std::min(x, y) + 0.05);
}

// `top` may be translucent.
Color over(Color top, Color below) { return below.mix(top.withAlpha(1.0f), static_cast<float>(top.a) / 255.0f).withAlpha(1.0f); }

struct Named { const char* name; Color color; };

void readable(const Theme& t, Named ink, const std::vector<Named>& grounds, double least) {
    for (const auto& ground : grounds) {
        INFO(t.id << ": " << ink.name << " on " << ground.name);
        CHECK(contrast(ink.color, over(ground.color, t.panel)) >= least);
    }
}

std::vector<juce::File> themeFiles() {
    const juce::File folder(juce::String::fromUTF8(BITLODY_SOURCE_DIR) + "/assets/themes");
    std::vector<juce::File> files;
    for (const auto& f : folder.findChildFiles(juce::File::findFiles, false, "*.theme.json")) files.push_back(f);
    return files;
}

Json parsed(const juce::File& file) { return Json::parse(file.loadFileAsString().toStdString()); }

}  // namespace

TEST_CASE("the theme files are complete and all of them are in the program", "[themes]") {
    const auto files = themeFiles();
    REQUIRE(files.size() == 4);
    std::set<std::string> ids, names, namesZh;
    std::set<int> orders;
    for (const auto& file : files) {
        INFO(file.getFileName());
        const Json j = parsed(file);
        std::string problems;
        const Theme t = Theme::fromJson(j, &problems);
        CHECK(problems.empty());
        CHECK(file.getFileName().toStdString() == t.id + ".theme.json");
        CHECK(j.contains("nameZh"));
        CHECK(ids.insert(t.id).second);
        CHECK(names.insert(t.name).second);
        CHECK(namesZh.insert(t.nameZh).second);
        CHECK(orders.insert(j.value("order", -1)).second);
        CHECK(findTheme(t.id).id == t.id);
        CHECK(findTheme(t.id).accent == t.accent);
    }
    REQUIRE(allThemes().size() == files.size());
    CHECK(allThemes().front().id == "slate");
    CHECK(findTheme("no such theme").id == "slate");
    CHECK(std::count_if(allThemes().begin(), allThemes().end(), [](const Theme& t) { return !t.dark; }) == 1);
}

TEST_CASE("track colours can be told apart", "[themes]") {
    for (const auto& t : allThemes())
        for (int a = 0; a < 16; ++a)
            for (int b = a + 1; b < 16; ++b) {
                const Color x = t.track(a).base, y = t.track(b).base;
                INFO(t.id << ": " << a << " and " << b);
                CHECK(std::abs(x.r - y.r) + std::abs(x.g - y.g) + std::abs(x.b - y.b) >= 28);
            }
}

TEST_CASE("texts are readable in every theme", "[themes]") {
    for (const auto& t : allThemes()) {
        const std::vector<Named> surfaces = {{"panel", t.panel}, {"panelHeader", t.panelHeader}, {"inset", t.inset}, {"popup", t.popup}, {"laneA", t.laneA}, {"laneB", t.laneB}};
        std::vector<Named> everywhere = surfaces;
        for (const Named& n : {Named{"window", t.window}, Named{"raised", t.raised}, Named{"raisedHover", t.raisedHover}, Named{"raisedPressed", t.raisedPressed}, Named{"accentSoft", t.accentSoft}, Named{"aiSoft", t.aiSoft}})
            everywhere.push_back(n);
        readable(t, {"text", t.text}, everywhere, 4.5);
        readable(t, {"textDim", t.textDim}, surfaces, 4.5);
        readable(t, {"textFaint", t.textFaint}, surfaces, 3.0);
        readable(t, {"textDim", t.textDim}, {{"raised", t.raised}}, 3.0);        // icons of quiet buttons
        readable(t, {"textOnAccent", t.textOnAccent},
                 {{"accent", t.accent}, {"play", t.play}, {"record", t.record}, {"mute", t.mute}, {"solo", t.solo}, {"ai", t.ai}, {"good", t.good}, {"warn", t.warn}, {"danger", t.danger}, {"keyDown", t.keyDown}, {"loop", t.loop}}, 4.5);
        readable(t, {"lcdText", t.lcdText}, {{"lcd", t.lcd}}, 4.5);
        readable(t, {"lcdDim", t.lcdDim}, {{"lcd", t.lcd}}, 3.0);
        readable(t, {"keyText", t.keyText}, {{"keyWhite", t.keyWhite}}, 3.0);
        for (int i = 0; i < 16; ++i) {
            const TrackColors& track = t.track(i);
            INFO("track colour " << i);
            readable(t, {"clipTitle", track.clipTitle}, {{"clipHeader", track.clipHeader}}, 4.5);
            readable(t, {"paint::onFill", paint::onFill(t, track.base)}, {{"track colour", track.base}}, 4.5);
        }
    }
}

TEST_CASE("signs and marks stand out in every theme", "[themes]") {
    for (const auto& t : allThemes()) {
        const std::vector<Named> surfaces = {{"panel", t.panel}, {"panelHeader", t.panelHeader}, {"inset", t.inset}, {"popup", t.popup}};
        for (const Named& n : {Named{"accent", t.accent}, Named{"play", t.play}, Named{"record", t.record}, Named{"mute", t.mute}, Named{"solo", t.solo}, Named{"ai", t.ai}, Named{"good", t.good}, Named{"warn", t.warn}, Named{"danger", t.danger}})
            readable(t, n, surfaces, 3.0);
        readable(t, {"playhead", t.playhead}, {{"laneA", t.laneA}, {"laneB", t.laneB}, {"rowWhite", t.rowWhite}, {"rowBlack", t.rowBlack}, {"inset", t.inset}}, 3.0);
        for (int i = 0; i < 16; ++i) {
            const TrackColors& track = t.track(i);
            INFO("track colour " << i);
            readable(t, {"note", track.note}, {{"clipTop", track.clipTop}, {"clipBottom", track.clipBottom}}, 3.0);
        }
        // Steps between surfaces are soft but must be there.
        INFO(t.id);
        CHECK(contrast(t.panel, t.window) >= 1.08);
        CHECK(contrast(t.panel, t.popup) >= 1.08);
        CHECK(contrast(t.panel, t.raised) >= 1.1);
        CHECK(contrast(t.raised, t.raisedHover) >= 1.02);
        CHECK(contrast(t.panel, t.inset) >= 1.05);
        CHECK(contrast(t.panel, t.line) >= 1.1);
    }
}

TEST_CASE("rows of menus and of the palette are readable with and without the highlight", "[themes]") {
    for (const auto& t : allThemes()) {
        const std::vector<Named> plain = {{"top of the box", bodyFill(t).top}, {"bottom of the box", bodyFill(t).bottom}};
        const RowInk ink = rowInk(t, false), lit = rowInk(t, true);
        readable(t, {"text", ink.text}, plain, 4.5);
        readable(t, {"danger", ink.danger}, plain, 4.5);
        readable(t, {"typed characters", ink.typed}, plain, 4.5);
        readable(t, {"detail", ink.detail}, plain, 3.0);
        readable(t, {"icon", ink.icon}, plain, 3.0);

        const std::vector<Named> row = {{"highlight", rowFill(t)}}, danger = {{"highlight of a dangerous item", rowFill(t, true)}};
        readable(t, {"text", lit.text}, row, 4.5);
        readable(t, {"typed characters", lit.typed}, row, 4.5);
        readable(t, {"detail", lit.detail}, row, 4.0);
        readable(t, {"icon", lit.icon}, row, 3.0);
        readable(t, {"icon of an AI item", t.ai}, row, 3.0);
        readable(t, {"danger", lit.danger}, danger, 4.5);
        INFO(t.id);
        CHECK(contrast(rowFill(t), t.popup) >= 1.12);          // the highlight itself is visible
        CHECK(contrast(rowFill(t, true), t.popup) >= 1.12);
    }
}
