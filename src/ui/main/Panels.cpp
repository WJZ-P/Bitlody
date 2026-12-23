#include "ui/Panels.h"

#include "ui/main/MainView.h"

#include <utility>

namespace bitlody::ui {

std::unique_ptr<View> createConcept(UiContext&, int page);

namespace {
using Factory = std::unique_ptr<View> (*)(UiContext&);
constexpr std::pair<const char*, Factory> kFactories[] = {
    {"main", [](UiContext& ui) -> std::unique_ptr<View> { return std::make_unique<MainView>(ui); }},
    {"top_bar", createTopBar}, {"browser", createBrowser}, {"arrangement", createArrangement}, {"piano_roll", createPianoRoll}, {"step_grid", createStepGrid},
    {"mixer", createMixer}, {"devices", createDeviceChain}, {"audio_clip", createAudioEditor}, {"ai_panel", createAiPanel}, {"status_bar", createStatusBar}, {"gallery", createGallery},
    {"settings", [](UiContext& ui) { return createSettings(ui); }}, {"welcome", createWelcome},
    {"concept", [](UiContext& ui) { return createConcept(ui, 0); }}, {"concept2", [](UiContext& ui) { return createConcept(ui, 1); }}, {"concept3", [](UiContext& ui) { return createConcept(ui, 2); }},
};
}  // namespace

std::unique_ptr<View> createPanel(const std::string& name, UiContext& ui) {
    for (const auto& [n, factory] : kFactories)
        if (name == n) return factory(ui);
    return nullptr;
}

const std::vector<std::string>& panelNames() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> out;
        for (const auto& [n, factory] : kFactories) out.emplace_back(n);
        return out;
    }();
    return names;
}

}  // namespace bitlody::ui
