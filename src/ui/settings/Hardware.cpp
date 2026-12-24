#include "ui/settings/Hardware.h"

#include "engine/Engine.h"
#include "ui/View.h"

namespace bitlody::ui {

namespace {

std::vector<std::string> strings(const juce::StringArray& list) {
    std::vector<std::string> out;
    for (const auto& s : list) out.push_back(fromJuce(s));
    return out;
}

void pulse(UiContext& ui, AudioState& s) {
    Engine& engine = ui.engine();
    s.load = engine.cpuLoad();
    s.dropouts = engine.dropouts();
    s.latencyMs = engine.latencyMs();
}

AudioState read(UiContext& ui) {
    AudioState s;
    juce::AudioDeviceManager& manager = ui.engine().audioDevices();
    for (auto* type : manager.getAvailableDeviceTypes()) s.systems.push_back(fromJuce(type->getTypeName()));
    s.system = fromJuce(manager.getCurrentAudioDeviceType());
    if (auto* type = manager.getCurrentDeviceTypeObject()) {
        s.outputs = strings(type->getDeviceNames(false));
        s.inputs = strings(type->getDeviceNames(true));
    }
    const auto setup = manager.getAudioDeviceSetup();
    s.error = ui.engine().audioError();
    if (auto* device = manager.getCurrentAudioDevice()) {
        s.open = device->isOpen() && s.error.empty();
        s.output = fromJuce(setup.outputDeviceName);
        s.input = fromJuce(setup.inputDeviceName);
        for (const double r : device->getAvailableSampleRates()) s.rates.push_back(r);
        for (const int b : device->getAvailableBufferSizes()) s.buffers.push_back(b);
        s.rate = device->getCurrentSampleRate();
        s.buffer = device->getCurrentBufferSizeSamples();
        s.hasPanel = device->hasControlPanel();
    }
    pulse(ui, s);
    return s;
}

void showPanel(UiContext& ui) {
    juce::AudioDeviceManager& manager = ui.engine().audioDevices();
    // True: the driver wants to be started again with what was chosen there.
    if (auto* device = manager.getCurrentAudioDevice(); device != nullptr && device->showControlPanel()) {
        manager.closeAudioDevice();
        manager.restartLastAudioDevice();
    }
}

struct Listening { juce::AudioDeviceManager::LevelMeter::Ptr output, input; };

float level(UiContext& ui, bool input) {
    juce::AudioDeviceManager& manager = ui.engine().audioDevices();
    return static_cast<float>((input ? manager.getInputLevelGetter() : manager.getOutputLevelGetter())->getCurrentLevel());
}

void connectClient(UiContext& ui, const std::string& cli, const std::string& client, Hardware::Done done) {
    struct Outcome { bool ok = false; std::string text; };
    const auto outcome = std::make_shared<Outcome>();
    ui.inBackground([outcome, cli, client] {
        juce::ChildProcess process;
        if (!process.start(juce::StringArray{toJuce(cli), "setup", toJuce(client), "--write"})) return;
        outcome->text = fromJuce(process.readAllProcessOutput().trim());
        outcome->ok = process.waitForProcessToFinish(5000) && process.getExitCode() == 0;
    }, [outcome, done = std::move(done)] { done(outcome->ok, outcome->text); });
}

}  // namespace

Hardware& hardware() {
    static Hardware h = {
        read,
        pulse,
        [](UiContext& ui, const Json& params) { return ui.ask("audio_device_set", params); },
        [](UiContext& ui) { ui.engine().audioDevices().playTestSound(); },
        showPanel,
        [](UiContext& ui) -> std::shared_ptr<void> {
            juce::AudioDeviceManager& manager = ui.engine().audioDevices();
            return std::make_shared<Listening>(Listening{manager.getOutputLevelGetter(), manager.getInputLevelGetter()});
        },
        level,
        [](UiContext& ui) { return ui.engine().midi().inputs(); },
        connectClient,
        [](const std::string& address) { juce::URL(toJuce(address)).launchInDefaultBrowser(); },
    };
    return h;
}

}  // namespace bitlody::ui
