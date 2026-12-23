// Pictures of the right end in states that need hardware or a connected AI. Not part of the normal run:
//     BITLODY_PICTURES=/some/folder test_ui_statusbar "[pictures]"
#include "api/Session.h"
#include "gfx/Image.h"
#include "ui/Frame.h"
#include "ui/Input.h"
#include "ui/overlay/OverlayLayer.h"
#include "ui/statusbar/Connections.h"
#include "ui/statusbar/StatusItem.h"

#include <juce_events/juce_events.h>

#include <catch_amalgamated.hpp>

#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

using namespace bitlody;
using namespace bitlody::ui;
using namespace bitlody::ui::statusbar;

TEST_CASE("pictures of devices, keyboards and AIs", "[.][pictures]") {
    const char* const folder = std::getenv("BITLODY_PICTURES");
    if (folder == nullptr) return;
    const juce::ScopedJuceInitialiser_GUI init;
    SessionOptions options;
    options.openAudioDevice = options.startServer = false;
    const auto session = createSession(options);
    static gfx::Resources resources;
    UiContext ui(*session, resources);

    struct Row final : View {
        using View::View;
        void draw(Canvas& c) override { c.rect(area(), theme().window); }
        std::vector<std::unique_ptr<StatusItem>> items;
        void add(StatusItem::Look look, bool busy = false, bool blink = false) {
            items.push_back(std::make_unique<StatusItem>(ui, "item"));
            items.back()->setLook(std::move(look));
            items.back()->setBusy(busy);
            if (blink) items.back()->blink();
            const int x = items.size() > 1 ? items[items.size() - 2]->getRight() + 4 : 4;
            items.back()->setBounds(x, getHeight() - 22, items.back()->widthFor(StatusItem::Room::full), 22);
            addAndMakeVisible(*items.back());
        }
    };
    AudioFacts audio;
    audio.driver = "ASIO";
    audio.device = "Focusrite USB ASIO";
    audio.sampleRate = 48000;
    audio.latencyMs = 5.3;
    AudioFacts none;
    AiFacts ai, waiting, failed;
    ai.server = waiting.server = AiFacts::Server::running;
    ai.port = waiting.port = 8737;
    ai.clients = {"Claude Code", "Codex"};
    failed.server = AiFacts::Server::failed;
    for (const char* theme : {"slate", "milk", "night", "matcha"}) {
        ui.theme = &findTheme(theme);
        for (const bool chinese : {true, false}) {
            ui.chinese = chinese;
            Row row(ui);
            row.setSize(1240, 22);
            row.setVisible(true);
            row.add(audioLook(ui, audio, 0));
            row.add(audioLook(ui, audio, 3));
            row.add(audioLook(ui, none, 0));
            row.add(midiLook(ui, {{"Launchkey Mini MK3"}, 0}));
            row.add(midiLook(ui, {{"Launchkey Mini MK3"}, 0}), false, true);
            row.add(midiLook(ui, {}));
            row.add(aiLook(ui, waiting));
            row.add(aiLook(ui, ai), true);
            row.add(aiLook(ui, failed));
            FrameMaker frames(ui, row);
            gfx::DrawList list;
            for (int i = 0; i < 4; ++i) frames.make(1.0 + i / 60.0, 2480, 44, 2.0f, list, true);
            CHECK(gfx::savePng(renderView(ui, row, 2.0f), std::string(folder) + "/status_" + theme + (chinese ? "_zh" : "_en") + ".png"));
        }
    }
}
