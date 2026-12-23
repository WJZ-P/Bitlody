// Bitlody desktop application.
//
//   Bitlody [song.bitlody]        opens the window
//     --headless                  no window; the API server runs until the program is stopped
//     --port <n>                  port of the API server
//     --no-audio                  do not open an audio device
//     --settings-dir <folder>     use another settings folder (for tests)
//     --view <panel>              show a single panel, for development
//     --gl-check <folder>         compare the OpenGL and the software renderer, write a report and quit
//     --scan-plugin ...           internal: scan one plug-in in this process
#include "app/Autosave.h"
#include "api/ErrorText.h"
#include "app/Log.h"
#include "app/MainWindow.h"
#include "ui/View.h"

namespace bitlody {

using ui::toJuce;

class App final : public juce::JUCEApplication {
public:
    const juce::String getApplicationName() override { return "Bitlody"; }
    const juce::String getApplicationVersion() override { return BITLODY_VERSION; }

    // Plug-in scanners are child processes of the same program, so only plain starts are limited to one.
    bool moreThanOneInstanceAllowed() override {
        for (const auto& a : getCommandLineParameterArray())
            if (a == "--scan-plugin" || a == "--headless" || a == "--settings-dir" || a == "--view" || a == "--new-window") return true;
        return false;
    }

    void initialise(const juce::String&) override {
        const auto args = getCommandLineParameterArray();
        if (PluginHost::runScannerCommand(args)) {
            quit();
            return;
        }
        const auto option = [&](const char* name) { const int i = args.indexOf(name); return i >= 0 ? args[i + 1] : juce::String(); };

        SessionOptions options;
        options.settingsDir = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                                 #if JUCE_MAC
                                  .getChildFile("Application Support")
                                 #endif
                                  .getChildFile("Bitlody");
        if (const auto dir = option("--settings-dir"); dir.isNotEmpty()) options.settingsDir = juce::File::getCurrentWorkingDirectory().getChildFile(dir);
        log_ = std::make_unique<Log>(options.settingsDir);
        options.scannerProgram = juce::File::getSpecialLocation(juce::File::currentExecutableFile);
        options.port = option("--port").getIntValue();
        options.openAudioDevice = !args.contains("--no-audio");
        const auto abandoned = Autosave::findAbandoned(options.settingsDir);

        session_ = createSession(options);
        session_->ui.requestQuit = [] { juce::MessageManager::callAsync([] { JUCEApplication::getInstance()->systemRequestedQuit(); }); };
        autosave_ = std::make_unique<Autosave>(*session_);
        if (!args.contains("--headless")) {
            const auto panel = option("--view");
            window_ = std::make_unique<MainWindow>(*session_, panel.isEmpty() ? std::string("main") : panel.toStdString());
        }

        const bool opened = openSongFrom(args);
        if (const auto folder = option("--gl-check"); folder.isNotEmpty() && window_) window_->checkRenderer(juce::File::getCurrentWorkingDirectory().getChildFile(folder));
        else if (!opened && window_ && abandoned != juce::File()) window_->offerRecovery(abandoned);
    }

    void shutdown() override {
        window_.reset();
        autosave_.reset();
        session_.reset();
        log_.reset();
    }

    void anotherInstanceStarted(const juce::String& commandLine) override {
        openSongFrom(juce::StringArray::fromTokens(commandLine, true));
        if (window_) window_->toFront(true);
    }

    void systemRequestedQuit() override {
        if (window_) window_->confirmDiscard([] { quit(); });
        else quit();
    }

private:
    bool openSongFrom(const juce::StringArray& args) {
        for (const auto& a : args) {
            const auto path = a.unquoted();
            if (a.startsWith("-") || !path.endsWithIgnoreCase(".bitlody")) continue;
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile(path);
            const auto open = [this, file] {
                if (const auto r = session_->openSong(file); !r) {
                    juce::Logger::writeToLog("Bitlody: " + toJuce(r.error().message));
                    if (session_->ui.toast) session_->ui.toast(errorText(r.error(), session_->chinese()), "error");
                }
            };
            if (window_) window_->confirmDiscard(open);
            else open();
            return true;
        }
        return false;
    }

    std::unique_ptr<Log> log_;
    std::unique_ptr<Session> session_;
    std::unique_ptr<Autosave> autosave_;
    std::unique_ptr<MainWindow> window_;
};

}  // namespace bitlody

START_JUCE_APPLICATION(bitlody::App)
