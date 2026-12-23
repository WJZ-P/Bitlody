// Pictures of the settings on the made-up computer, to look at: test_ui_settings "[pictures]" writes them into the
// folder of the environment variable BITLODY_PICTURES. Not part of the normal run.
#include "Rig.h"

#include "ui/settings/Pages.h"

using namespace bitlody;
using namespace bitlody::ui;
using namespace bitlody::ui::test;

namespace {

struct Look { const char *theme, *language; int width, height; float scale; };

void save(Rig& rig, const juce::File& folder, const std::string& name, float scale) {
    rig.frames(40);
    const gfx::Image image = renderView(rig.ui(), *rig.root, scale);
    REQUIRE(gfx::savePng(image, fromJuce(folder.getChildFile(toJuce(name + ".png")).getFullPathName())));
}

}  // namespace

TEST_CASE("pictures", "[.][pictures]") {
    const auto where = juce::SystemStats::getEnvironmentVariable("BITLODY_PICTURES", {});
    REQUIRE(where.isNotEmpty());
    const juce::File folder(where);
    folder.createDirectory();
    for (const Look& look : {Look{"slate", "zh", 1280, 800, 1.0f}, Look{"milk", "en", 1280, 800, 1.0f}, Look{"night", "zh", 900, 560, 1.5f}, Look{"matcha", "en", 683, 384, 2.0f}}) {
        Rig rig(look.width, look.height);
        rig.context->theme = &findTheme(look.theme);
        rig.context->chinese = std::string(look.language) == "zh";
        rig.computer.level = 0.4f;
        const std::string suffix = std::string("_") + look.theme;
        rig.openWelcome();
        save(rig, folder, "welcome" + suffix, look.scale);
        rig.key("esc");
        rig.frames();
        rig.messages();
        for (const auto& page : settingsPages()) {
            rig.openSettings(page.id);
            save(rig, folder, page.id + suffix, look.scale);
            // The rest of a long page
            if (auto* scroll = dynamic_cast<ScrollView*>(rig.find("settings." + page.id)); scroll != nullptr && scroll->content()->getHeight() > scroll->getHeight() + 4) {
                scroll->scrollTo(0.0f, 100000.0f, false);
                save(rig, folder, page.id + suffix + "_end", look.scale);
            }
            rig.key("esc");
            rig.frames();
            rig.messages();
        }
        // When something is wrong
        rig.computer.audio.open = false;
        rig.computer.audio.system = "ASIO";
        rig.computer.audio.error = "Couldn't create the ASIO buffers";
        rig.computer.inputs.clear();
        rig.openSettings("audio");
        save(rig, folder, "audio_error" + suffix, look.scale);
        rig.view().showPage("midi");
        save(rig, folder, "midi_none" + suffix, look.scale);
    }
}
