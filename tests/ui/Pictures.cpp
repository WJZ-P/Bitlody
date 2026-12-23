// Pictures of the whole window in states that a script cannot reach, to look at: test_ui "[pictures]" writes them into
// the folder of the environment variable BITLODY_PICTURES; BITLODY_SONG is the song in it. Not part of the normal run.
#include "Rig.h"

#include "gfx/Image.h"
#include "ui/Frame.h"

using namespace bitlody;
using namespace bitlody::ui;
using namespace bitlody::ui::test;

namespace {

struct Look { const char *theme, *language; int width, height; float scale; };

juce::File fromEnvironment(const char* name) {
    const auto path = juce::SystemStats::getEnvironmentVariable(name, {});
    return path.isEmpty() ? juce::File() : juce::File(path);
}

}  // namespace

TEST_CASE("pictures of the window", "[.][pictures]") {
    const juce::File folder = fromEnvironment("BITLODY_PICTURES"), song = fromEnvironment("BITLODY_SONG");
    REQUIRE(folder != juce::File());
    folder.createDirectory();
    for (const Look& look : {Look{"slate", "zh", 1720, 968, 1.0f}, Look{"milk", "en", 1366, 768, 1.0f}, Look{"night", "zh", 1100, 640, 1.5f}, Look{"matcha", "en", 683, 384, 2.0f}}) {
        Rig rig(look.width, look.height, {}, [&](Session& s) {
            if (song.existsAsFile()) REQUIRE(s.openSong(song));
        });
        rig.ui().theme = &findTheme(look.theme);
        rig.ui().chinese = std::string(look.language) == "zh";
        int number = 0;
        const auto save = [&](const std::string& name, int frames = 40) {
            rig.frames(frames);
            const auto file = folder.getChildFile(toJuce(std::string(look.theme) + "_" + std::to_string(++number) + "_" + name + ".png"));
            REQUIRE(gfx::savePng(renderView(rig.ui(), *rig.window, look.scale), fromJuce(file.getFullPathName())));
        };
        const float midX = static_cast<float>(look.width) * 0.5f, midY = static_cast<float>(look.height) * 0.4f;

        // An AI has a suggestion
        const std::string id = rig.session->proposals().begin("Strings for the last chorus", Actor::ai("Claude Code")).id;
        rig.session->runAs(Actor::ai("Claude Code"), id, "track_add", {{"name", "Strings"}}, [](CommandResult r) { REQUIRE(r); });
        auto& store = rig.session->proposals();
        store.find(id)->state = Proposal::State::ready;
        store.touched(*store.find(id));
        save("proposal");
        rig.key("esc");
        save("rejected", 12);
        rig.frames(400);

        const RectF split = rig.area("dock.divider");
        rig.input->move(split.cx(), split.cy());
        save("divider");
        const RectF tabs = rig.area("dock.tabs");
        rig.input->click(tabs.x + 20.0f, tabs.cy(), juce::ModifierKeys(juce::ModifierKeys::rightButtonModifier));
        save("tab_menu");
        rig.key("esc");
        rig.click("dock.full");
        save("full_dock");
        rig.click("dock.full");
        rig.key("f4");
        save("no_ai", 5);
        rig.key("f8");
        rig.click("dock.open");
        save("only_arrangement");
        rig.click("dock.open");
        rig.key("f8");

        rig.context->overlay->startDrag(fileDrag(rig.ui(), {juce::File("/songs/Night drive.bitlody")}), *rig.window);
        rig.context->overlay->dragMoved(midX, midY);
        save("drop");
        rig.context->overlay->dragEnded(false);
        rig.key("ctrl+k");
        save("palette");
        rig.key("esc");
        rig.key("ctrl+t");
        rig.hold('Z');
        rig.hold('G');
        save("typing");
        rig.letGo('Z');
        rig.letGo('G');
        rig.key("ctrl+t");
        rig.key("ctrl+5");
        save("devices");
        runShortcut(rig.ui(), "song.new");
        save("new_song");
    }
}
