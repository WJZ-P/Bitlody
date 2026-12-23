// Pictures for people, of what shot_mixer cannot show: the tools in the tab bar, proposals of an AI, things in motion.
// Not part of the normal run:
//
//     BITLODY_SHEETS=/tmp/sheets test_ui_mixer "[.picture]"
#include "Rig.h"

#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

std::string folder() {
    const char* const name = std::getenv("BITLODY_SHEETS");
    return name != nullptr ? name : "";
}

void save(const gfx::Image& image, const std::string& name) { REQUIRE(gfx::savePng(image, folder() + "/" + name + ".png")); }

// The test song of the interface, in Chinese as its author sees it.
struct Stage : Rig {
    Stage(int width, int height, const char* themeId = "slate", bool chinese = true) : Rig(width, height) {
        ui.theme = &findTheme(themeId);
        ui.chinese = chinese;
        REQUIRE(session->openSong(juce::File(BITLODY_SOURCE_DIR).getChildFile("tests/data/ui_song.bitlody")));
        settle();
    }
    gfx::Image picture(float scale = 2.0f) { return renderView(ui, root, scale); }
    gfx::Image part(RectF r, float scale = 2.0f) {
        const auto at = [scale](float v) { return static_cast<int>(std::lround(v * scale)); };
        return picture(scale).cropped(at(r.x), at(r.y), at(r.w), at(r.h));
    }
};

// Pictures side by side, for motion.
gfx::Image strip(const std::vector<gfx::Image>& images) {
    const int gap = 8, w = images.front().width, h = images.front().height, n = static_cast<int>(images.size());
    gfx::Image all(n * (w + gap) - gap, h, 0xFF101010u);
    for (int i = 0; i < n; ++i)
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) all.at(i * (w + gap) + x, y) = images[static_cast<std::size_t>(i)].at(x, y);
    return all;
}

// The dock around the mixer: a tab bar with the tools of the panel at its right end.
class TabBar final : public View {
public:
    explicit TabBar(UiContext& context) : View(context) {}
    void draw(Canvas& c) override {
        const Theme& t = theme();
        gfx::BoxStyle s;
        s.fill = t.panelHeader;
        s.radius = t.panelRadius;
        s.corners = gfx::topCorners;
        c.box(area(), s);
        c.text(gfx::fonts::body, 14.0f, 23.0f, ui.tr("Mixer", "混音台"), t.text);
        c.box({12.0f, 33.0f, 44.0f, 2.0f}, t.accent, 1.0f);
    }
};

const TrackId kDrums(12), kBass(17), kPiano(23), kLead(30), kArp(37), kStrings(42), kVoice(49), kReverb(4), kDelay(6);

}  // namespace

TEST_CASE("the tools in the tab bar", "[.picture]") {
    if (folder().empty()) return;
    for (const char* theme : {"slate", "night", "matcha", "milk"})
        for (const bool chinese : {true, false}) {
            Stage r(1160, 400, theme, chinese);
            TabBar bar(r.ui);
            r.root.addAndMakeVisible(bar);
            bar.setBounds(0, 0, 1160, 36);
            r.panel->setBounds(0, 36, 1160, 364);
            View& tools = *r.panel->dockTools();
            bar.addAndMakeVisible(tools);
            tools.setBounds(500, 0, 660, 36);
            r.settle();
            r.input.move(r.where("mixer.tools.sends").cx(), 18.0f);
            r.run(0.4);
            save(r.picture(), std::string("dock-") + theme + (chinese ? "-zh" : "-en"));
            bar.removeChildComponent(&tools);
        }
}

TEST_CASE("what an AI proposes", "[.picture]") {
    if (folder().empty()) return;
    for (const char* theme : {"slate", "milk"}) {
        Stage r(1160, 364, theme);
        const std::string id = r.session->proposals().begin("让人声更突出", Actor::ai("Claude")).id;
        const auto propose = [&](const std::string& name, Json params) {
            bool done = false;
            r.session->runAs(Actor::ai("Claude"), id, name, std::move(params), [&](CommandResult result) {
                INFO(name << ": " << (result ? std::string() : result.error().message));
                CHECK(result.ok());
                done = true;
            });
            REQUIRE(r.waitUntil([&] { return done; }));
        };
        propose("track_set", {{"track", kDrums.str()}, {"volume", -8}, {"pan", 0.4}});
        propose("track_mute", {{"track", kBass.str()}, {"on", true}});
        propose("send_set", {{"track", kPiano.str()}, {"to", kDelay.str()}, {"level", -6}});
        propose("device_add", {{"track", kStrings.str()}, {"device", "eq"}});
        propose("device_remove", {{"device", "d33"}});
        propose("track_remove", {{"track", kArp.str()}});
        propose("track_add", {{"name", "合唱团"}, {"sound", "poly"}});
        r.settle();
        r.run(0.3);
        save(r.picture(), std::string("proposal-") + theme);
    }
}

TEST_CASE("strips in motion", "[.picture]") {
    if (folder().empty()) return;
    Stage r(1160, 364);
    const auto film = [&](const std::string& name, RectF part, int count, int step) {
        std::vector<gfx::Image> images;
        for (int i = 0; i < count; ++i) {
            for (int k = 0; k < step; ++k) {
                r.ui.requestFrame();
                r.frame();
            }
            images.push_back(r.part(part, 1.0f));
        }
        save(strip(images), name);
    };
    const RectF bass = r.strip(kBass).areaIn(r.root);
    r.ai("track_add", {{"name", "合唱团"}, {"before", kPiano.str()}});
    film("strip-made", {bass.x - 8.0f, 0.0f, 260.0f, 364.0f}, 7, 2);
    r.settle();
    r.command("track_remove", {{"track", kPiano.str()}});
    film("strip-deleted", {bass.x - 8.0f, 0.0f, 420.0f, 364.0f}, 6, 2);
    r.settle();
    // In the hand
    r.press("mixer." + kVoice.str() + ".name");
    for (int i = 1; i <= 20; ++i) r.move(static_cast<float>(-i) * 9.0f, 0.0f);
    r.run(0.4);
    save(r.picture(), "strip-dragged");
    r.release();
    // A device on its way to another strip
    r.press("mixer.d14");
    for (int i = 1; i <= 20; ++i) r.move(static_cast<float>(i) * 9.0f, static_cast<float>(i) * 0.6f);
    r.run(0.4);
    save(r.picture(), "device-dragged");
    r.key("esc");
    r.release();
    // A group that folds
    r.group({kLead, kArp}, "旋律组");
    const TrackId group = r.track(kLead).parent;
    const RectF at = r.strip(group).areaIn(r.root);
    r.command("track_view", {{"track", group.str()}, {"folded", true}});
    film("group-folds", {at.x - 8.0f, 0.0f, 340.0f, 364.0f}, 7, 2);
    r.settle();
    save(r.picture(), "group-folded");
}
