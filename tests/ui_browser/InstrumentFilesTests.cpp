// Search, preview and replace local instrument sounds without touching a real library or plug-in.
#include "Rig.h"

#include "analog/SoundFontFile.h"
#include "core/Diff.h"
#include "ui/browser/Actions.h"
#include "ui/browser/PreviewStrip.h"

#include <string>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

struct Files : Rig {
    TempFolder disk;
    juce::File font = disk.at("Pebble.sf2"), rack = disk.at("Pebble Rack.NKI"), damaged = disk.at("Broken.vstpreset");

    explicit Files(const char* sound = "soundfont") {
        const auto bytes = FontWriter::write({fontTone(200, 10, 60)}, {{"Keys", 2, 7, {{0}}}});
        REQUIRE(font.replaceWithData(bytes.data(), bytes.size()));
        REQUIRE(rack.replaceWithText("not opened by Bitlody"));
        REQUIRE(damaged.replaceWithText("not a preset"));
        REQUIRE(session->run("track_add", {{"name", "Keys"}, {"sound", sound}}));
        ui.editor().track = ui.project().tracks.front()->id;
        ui.editor().notify();
        REQUIRE(session->run("library_folder_add", {{"folder", fromJuce(disk.file.getFullPathName())}}));
        openTab(3);
        REQUIRE(waitUntil([&] {
            if (!isShown("browser.samples")) return false;
            auto& t = tree("samples");
            const int row = t.rowOf(fileKey(font));
            return row >= 0 && t.rowAt(row).detail == (std::string(sound) == "soundfont" ? "Ready" : "SoundFont");
        }));
    }

    const Device& instrument() const { return *ui.project().tracks.front()->devices.front(); }
};

}  // namespace

TEST_CASE("browser finds instruments with library_search and previews them outside the song", "[instrument-files]") {
    Files r;
    const auto before = r.doc().snapshot();
    auto& t = r.tree("samples");
    const auto key = fileKey(r.font);
    REQUIRE(t.rowOf(key) >= 0);
    CHECK(t.rowAt(t.rowOf(key)).icon == "piano-keys");
    r.click(t, key);
    CHECK(r.waitUntil([&] { return r.ui.engine().isPreviewing(); }));
    CHECK(r.doc().snapshot() == before);
    r.type("Pebble");
    REQUIRE(r.waitUntil([&] { return r.isShown("browser.results") && r.tree("results").rowOf(key) >= 0; }));
    CHECK(r.tree("results").rowOf(fileKey(r.rack)) >= 0);
    const auto steps = r.doc().historyPosition();
    r.click(r.tree("results"), key, 2);
    REQUIRE(r.instrument().state->contains("file"));
    CHECK(r.instrument().state->at("program") == 7);
    CHECK(r.instrument().state->at("bank") == 2);
    CHECK(r.doc().historyPosition() == steps + 1);
    REQUIRE(r.doc().undo());
    CHECK(diffProjects(*before, r.ui.project()).empty());
}

TEST_CASE("the instrument browser distinguishes an unlinked rack, damaged file and missing favourite", "[instrument-files]") {
    Files r;
    const auto before = r.doc().snapshot();
    auto& t = r.tree("samples");
    const auto rack = fileKey(r.rack), bad = fileKey(r.damaged);
    REQUIRE(t.rowOf(rack) >= 0);
    REQUIRE(t.rowOf(bad) >= 0);
    REQUIRE(r.waitUntil([&] { return t.rowAt(t.rowOf(rack)).detail == "Link first" && t.rowAt(t.rowOf(bad)).detail == "Damaged"; }));
    r.click(t, rack, 2);
    CHECK_FALSE(r.view("browser.play").isEnabled());
    CHECK(r.doc().snapshot() == before);
    r.click(t, bad, 2);
    CHECK(r.doc().snapshot() == before);
    const auto absent = fileKey(r.disk.at("Offline.nki"));
    r.session->settings().set("library.favourites", Json::array({absent}));
    r.openTab(6);
    auto& stars = r.tree("favourites");
    REQUIRE(r.waitUntil([&] {
        const int row = stars.rowOf(absent);
        return row >= 0 && stars.rowAt(row).detail == "Missing";
    }));
    r.click(stars, absent);
    const auto& preview = dynamic_cast<browser::PreviewStrip&>(r.view("browser.preview")).subject();
    CHECK_FALSE(preview.canPlay);
    CHECK(preview.whyNot.find("missing") != std::string::npos);
    CHECK(r.doc().snapshot() == before);
    CHECK(r.ui.project().media.empty());
}

TEST_CASE("switching to a SoundFont keeps the old instrument until confirmed and validated", "[instrument-files]") {
    Files r("chip");
    const auto before = r.doc().snapshot();
    const auto steps = r.doc().historyPosition();
    r.click(r.tree("samples"), fileKey(r.font), 2);
    REQUIRE(r.ui.overlay->isModal());
    CHECK(r.doc().snapshot() == before);
    SECTION("cancel") {
        r.press(juce::KeyPress::escapeKey);
    }
    SECTION("file changed while the dialog was open") {
        REQUIRE(r.font.replaceWithText("damaged"));
        r.press(juce::KeyPress::returnKey);
    }
    SECTION("the accepted sound is one undo step") {
        r.press(juce::KeyPress::returnKey);
        REQUIRE(r.instrument().type == "soundfont");
        CHECK(r.instrument().state->at("program") == 7);
        CHECK(r.doc().historyPosition() == steps + 1);
        REQUIRE(r.doc().undo());
    }
    CHECK(diffProjects(*before, r.ui.project()).empty());
    CHECK(r.doc().historyPosition() == steps);
}
