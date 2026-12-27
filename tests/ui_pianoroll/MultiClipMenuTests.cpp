// Switching the writing clip through the same menu used for notes that coincide.
#include "Rig.h"

#include <array>
#include <cstddef>
#include <string>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;

TEST_CASE("the writing clip menu switches among three tracks without moving the view or editing the song") {
    Rig r;
    const std::array<TrackId, 3> tracks{r.addTrack("Piano"), r.addTrack("Harmony"), r.addTrack("Lead")};
    const std::vector<ClipId> clips{
        r.addClip(tracks[0], 0, 4, {{0, kStep, 60}}),
        r.addClip(tracks[1], 1, 4, {{0, kStep, 64}}),
        r.addClip(tracks[2], 2, 4, {{0, kStep, 67}})};
    r.addClip(r.addTrack("Reference"), 0, 4, {{0, kStep, 72}});
    r.command("ui_select", {{"clips", Json::array({clips[0].str(), clips[1].str(), clips[2].str()})}});
    r.settle();
    r.select({0});
    r.roll().time.place(1200.0, 0.08, false);     // before two of the clips begin
    r.roll().rows.place(55.0, 16.5, false);
    const auto snapshot = r.doc().snapshot();
    const double end = r.roll().time.end();
    for (std::size_t i = 0; i < 10; ++i) {
        r.click("roll.clip");
        const auto items = r.menu();
        REQUIRE(items.size() > clips.size());
        CHECK(items[clips.size()].separator);     // the reference track is not a target
        for (std::size_t k = 0; k < clips.size(); ++k) {
            const auto* track = r.song().findTrack(tracks[k]);
            REQUIRE(track != nullptr);
            CHECK(items[k].text.find(track->name) != std::string::npos);
            CHECK(items[k].swatch == r.ui.theme->track(track->color).base);
            CHECK(items[k].checked == (k == i % clips.size()));
        }
        const auto to = (i + 1) % clips.size();
        r.choose(items[to].text);
        CHECK(r.editor().clip == clips[to]);
        CHECK(r.editor().track == tracks[to]);
        CHECK(r.editor().clips == clips);
        CHECK(r.editor().notes.empty());
        CHECK(r.doc().snapshot() == snapshot);
        CHECK(r.roll().time.start() == Catch::Approx(1200.0));
        CHECK(r.roll().time.end() == Catch::Approx(end));
        CHECK(r.roll().time.scale() == Catch::Approx(0.08));
        CHECK(r.roll().rows.start() == Catch::Approx(55.0));
        CHECK(r.roll().rowHeight() == Catch::Approx(16.5f));
    }
    r.click("roll.clip");
    r.choose("Exit multi-clip view");
    CHECK(r.editor().clips == std::vector<ClipId>{clips[1]});
    CHECK_FALSE(r.roll().multiClip());
    r.click("roll.clip");
    CHECK(Rig::item(r.menu(), "Other clips of this track") != nullptr);
    CHECK(r.toasts.empty());
}

TEST_CASE("same-name clips on one track can be told apart and reached in a narrow toolbar") {
    Rig r;
    const TrackId track = r.addTrack("A very long track name that will not fit into the selector");
    const ClipId a = r.addClip(track, 0, 1, {}), b = r.addClip(track, 2, 1, {});
    r.show(a);
    r.editor().clips.push_back(b);               // the current clip did not change
    r.editor().notify();
    r.panel->setBounds(0, 0, 200, 420);
    r.settle();
    r.click("roll.clip");
    const auto items = r.menu();
    REQUIRE(items.size() >= 2);
    CHECK(items[0].text != items[1].text);
    CHECK(items[0].shortcut.find("1.1.1") != std::string::npos);
    CHECK(items[1].shortcut.find("3.1.1") != std::string::npos);
    r.choose(items[1].text);
    CHECK(r.editor().clip == b);
    REQUIRE(r.find("roll.clip") != nullptr);
    CHECK(r.find("roll.clip")->hintText().find("2/2") != std::string::npos);
    r.panel->setBounds(0, 0, 120, 420);
    r.ui.setLanguage("zh");
    r.settle();
    r.click("roll.more");
    CHECK(Rig::item(r.menu(), "选择写入片段") != nullptr);
    r.choose("退出联合视图");
    CHECK(r.editor().clips == std::vector<ClipId>{b});
    CHECK(r.toasts.empty());
}
