// Pictures of states that need installed plug-ins or saved presets, which shot_browser does not have. Not part of the
// normal run:  BITLODY_PICTURES=/some/folder test_ui_browser "[pictures]"
#include "Rig.h"

#include "gfx/Image.h"

#include <cstdlib>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

void save(Rig& r, const std::string& name) {
    const char* const folder = std::getenv("BITLODY_PICTURES");
    if (folder == nullptr) return;
    r.frame();
    const auto image = renderView(r.ui, r.root, 2.0f).cropped(0, 0, 2 * r.panel->getWidth(), 2 * r.panel->getHeight());
    CHECK(gfx::savePng(image, std::string(folder) + "/" + name + ".png"));
}

}  // namespace

TEST_CASE("pictures of plug-ins and presets", "[.][pictures]") {
    Rig r(true);
    r.ui.chinese = true;
    r.openTab(4);
    r.input.move(400.0f, 300.0f);
    r.run(30);
    save(r, "plugins");
    auto& tree = r.tree("plugins");
    tree.setOpen("group:failed", true, false);
    r.click(tree, "failed:Broken Reverb.vst3 crashed while it was loaded");
    r.run(30);
    save(r, "plugins_failed");

    const auto track = r.session->run("track_add", {{"type", "instrument"}, {"sound", "Pulse Hero"}, {"name", "Lead"}});
    REQUIRE(track);
    const auto id = track->data.at("track").get<std::string>();
    const auto device = r.ui.project().findTrack(*TrackId::parse(id))->devices.front()->id.str();
    for (const char* name : {"我的主音", "Dreamy Lead 2"}) REQUIRE(r.session->run("preset_save", {{"device", device}, {"name", name}, {"category", "Lead"}}));
    r.openTab(2);
    REQUIRE(r.waitUntil([&] { return r.tree("presets").rowOf("group:mine") >= 0; }));
    r.tree("presets").setOpen("group:mine", true, false);
    r.tree("presets").setOpen("group:sounds:Drums", true, false);
    r.input.move(400.0f, 300.0f);
    r.run(30);
    save(r, "presets");
}

TEST_CASE("pictures of a scan", "[.][pictures]") {
    // Answers the first question, whether it works at all, and is slow and unlucky with everything after that.
    Rig r(false, 640, "#!/bin/sh\nif [ \"$2\" = none ]; then echo '{\"format\":\"none\",\"file\":\"none\",\"plugins\":[]}' > \"$5\"; exit 0; fi\nsleep 0.1\nexit 1\n");
    r.ui.chinese = true;
    TempFolder folder;
    for (int i = 0; i < 40; ++i) REQUIRE(folder.at("Imaginary Synth " + std::to_string(i) + ".vst3").replaceWithText("not a plug-in"));
    auto& host = r.ui.engine().plugins();
    host.setScanOptions({2000, 1, false, {"VST3"}});
    host.addSearchFolder(folder.file);
    r.openTab(4);
    r.input.move(400.0f, 300.0f);
    r.run(30);
    save(r, "scan_before");
    host.scan();
    r.waitUntil([&] { return host.scanStatus().done > 10 || !host.scanStatus().running; });
    save(r, "scan_running");
    r.waitUntil([&] { return !host.scanStatus().running; });
    r.run(30);
    save(r, "scan_after");
}
