// The popup with sliders: quantize, strum, humanize...
#include "Rig.h"

#include "ui/controls/Controls.h"
#include "ui/pianoroll/Transform.h"

using namespace bitlody;
using namespace bitlody::testing;

namespace {

const char* const kCrooked = "60@40+440 64@500+300 67@1010+470";

void openCrooked(Rig& r) {
    r.open({{40, 440, 60}, {500, 300, 64}, {1010, 470, 67}});
    r.panel->notes().takeFocus();
}

template <class T>
T& control(Rig& r, const std::string& id) {
    INFO(id);
    auto* const c = dynamic_cast<T*>(r.find(id));
    REQUIRE(c != nullptr);
    return *c;
}

}  // namespace

TEST_CASE("the quantize panel shows its result at once, and Cancel takes it back") {
    Rig r;
    openCrooked(r);
    const auto before = r.steps();
    CHECK(r.key("alt+q"));
    REQUIRE(r.find("roll.transform_panel") != nullptr);
    CHECK(r.text() == "60@0+440 64@480+300 67@960+470");
    auto& strength = control<Slider>(r, "roll.transform.strength");
    strength.onChange(50.0);
    CHECK(r.text() == "60@20+440 64@490+300 67@985+470");    // from the notes as they were, not from the result before
    strength.onChange(0.0);
    CHECK(r.text() == kCrooked);
    strength.onChange(100.0);
    SECTION("Cancel") { r.click("roll.transform.cancel"); }
    SECTION("Esc") { CHECK(r.key("esc")); }
    CHECK(r.find("roll.transform_panel") == nullptr);
    CHECK(r.text() == kCrooked);
    CHECK(r.steps() == before);
    CHECK_FALSE(r.doc().inGroup());
}

TEST_CASE("the result of the panel is one step") {
    Rig r;
    openCrooked(r);
    const auto before = r.steps();
    CHECK(r.key("alt+q"));
    control<Slider>(r, "roll.transform.strength").onChange(50.0);
    control<Slider>(r, "roll.transform.strength").onChange(100.0);
    SECTION("with the button") { r.click("roll.transform.apply"); }
    SECTION("with Return") { CHECK(r.key("enter")); }
    SECTION("with a click somewhere else") { r.click(gfx::Point{4.0f, 456.0f}); }
    CHECK(r.find("roll.transform_panel") == nullptr);
    CHECK(r.text() == "60@0+440 64@480+300 67@960+470");
    CHECK(r.steps() == before + 1);
    r.command("edit_undo");
    CHECK(r.text() == kCrooked);
}

TEST_CASE("what was chosen in the panel is used by the key as well") {
    Rig r;
    openCrooked(r);
    CHECK(r.key("alt+q"));
    control<Slider>(r, "roll.transform.strength").onChange(50.0);
    r.click("roll.transform.cancel");
    CHECK(r.key("q"));
    CHECK(r.text() == "60@20+440 64@490+300 67@985+470");
}

TEST_CASE("only the selected notes are transformed") {
    Rig r;
    openCrooked(r);
    r.select({1});
    CHECK(r.key("alt+q"));
    CHECK(r.text() == "60@40+440 64@480+300 67@1010+470");
    CHECK(r.key("enter"));
}

TEST_CASE("a chord is strummed") {
    Rig r;
    r.open({{0, 960, 60}, {0, 960, 64}, {0, 960, 67}});
    r.panel->notes().takeFocus();
    CHECK(r.key("alt+s"));
    CHECK(r.key("enter"));
    const auto n = r.notes();
    CHECK(n[0].pitch == 60);
    CHECK(n[0].start < n[1].start);
    CHECK(n[1].start < n[2].start);
    CHECK(n[2].start < 240);
}

TEST_CASE("the panel survives everything that can happen to its notes") {
    Rig r;
    openCrooked(r);
    const ClipId clip = r.editor().clip;
    CHECK(r.key("alt+q"));
    SECTION("the clip is deleted") {
        REQUIRE(r.doc().edit(EditInfo("Delete", Actor::ai("Claude")), [&](Project& p) -> Result<void> {
            for (auto& t : p.tracks) t.edit().clips.clear();
            return {};
        }).ok());
        r.settle();
        CHECK(r.song().findClip(clip) == nullptr);
    }
    SECTION("another song is opened") {
        r.doc().load(Project::createEmpty());
        r.settle();
        CHECK(r.song().tracks.empty());
    }
    SECTION("the piano roll goes away") {
        r.panel.reset();
        CHECK(testing::text(r.song().findClip(clip)->midi->notes) == "60@0+440 64@480+300 67@960+470");
    }
    r.ui.overlay->close();
    r.run(0.1);
    CHECK_FALSE(r.doc().inGroup());
    CHECK(r.doc().edit(EditInfo("Something"), [](Project& p) -> Result<void> {
        p.title = "New";
        return {};
    }).ok());
}
