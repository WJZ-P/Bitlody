// Bitlody desktop application.
//
//   Bitlody [song.bitlody]        opens the window
//     --headless                  no window; the API server runs until the program is stopped
//     --port <n>                  port of the API server
//     --no-audio                  do not open an audio device
//     --settings-dir <folder>     use another settings folder (for tests)
//     --view <panel>              show a single panel, for development
//     --gl-check <folder>         compare the OpenGL and the software renderer, write a report and quit
//     --splash                    always show the small window while starting
//     --scan-plugin ...           internal: scan one plug-in in this process
//     --prepare-instrument ...    internal: validate a VST3 preset in this process
#include "app/Autosave.h"
#include "api/Recovery.h"
#include "api/ErrorText.h"
#include "app/Log.h"
#include "app/MainWindow.h"
#include "app/Splash.h"
#include "host/InstrumentFile.h"
#include "ui/View.h"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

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
        started_ = juce::Time::getMillisecondCounterHiRes();
        const auto args = getCommandLineParameterArray();
        if (args[0] == "--prepare-instrument") {
            host::runInstrumentImport(args);
            quit();
            return;
        }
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
        const auto abandoned = recovery::points(options.settingsDir);
        const bool headless = args.contains("--headless");
        const auto check = option("--gl-check"), panel = option("--view");

        steps_.push_back({"Starting the sound engine", "正在启动声音引擎", [this, options] {
            session_ = createSession(options);
            session_->ui.requestQuit = [] { juce::MessageManager::callAsync([] { JUCEApplication::getInstance()->systemRequestedQuit(); }); };
            autosave_ = std::make_unique<Autosave>(*session_);
        }});
        if (!headless) steps_.push_back({"Setting up the window", "正在布置界面", [this, panel] { window_ = std::make_unique<MainWindow>(*session_, panel.isEmpty() ? std::string("main") : panel.toStdString()); }});
        const bool song = std::any_of(args.begin(), args.end(), isSong);
        steps_.push_back({song ? "Opening the song" : "Almost there", song ? "正在打开歌曲" : "马上就好", [this, args, check, abandoned] {
            const bool opened = openSongFrom(args);
            if (check.isNotEmpty() && window_) window_->checkRenderer(juce::File::getCurrentWorkingDirectory().getChildFile(check));
            else if (!opened && window_ && !abandoned.empty()) {
                auto& settings = session_->settings();
                const auto newest = abandoned.front().getFileName().toStdString();
                if (settings.get<std::string>("recovery.offered", {}) != newest) {
                    settings.set("recovery.offered", newest);
                    window_->offerRecovery();
                }
            }
        }});

        const Json settings = Json::parse(options.settingsDir.getChildFile("settings.json").loadFileAsString().toStdString(), nullptr, false);
        if (!headless && check.isEmpty() && (args.contains("--splash") || Splash::isWanted(settings))) splash_ = std::make_unique<Splash>(settings);
        next(0);
    }

    void shutdown() override {
        steps_.clear();
        splash_.reset();
        window_.reset();
        autosave_.reset();
        session_.reset();
        log_.reset();
    }

    void anotherInstanceStarted(const juce::String& commandLine) override {
        const auto args = juce::StringArray::fromTokens(commandLine, true);
        if (!steps_.empty()) waiting_.addArray(args);           // still starting
        else openSongFrom(args);
        if (window_) window_->toFront(true);
    }

    void systemRequestedQuit() override {
        if (window_) window_->confirmDiscard([] { quit(); });
        else quit();
    }

private:
    struct Step {
        const char *text, *textZh;
        std::function<void()> run;
    };

    // One step of the start after the other. With the small window there is a moment between them, in which it is drawn.
    void next(std::size_t step) {
        if (step >= steps_.size()) {
            finish();
            return;
        }
        const auto run = [this, step] {
            if (step >= steps_.size()) return;                  // quit meanwhile
            steps_[step].run();
            next(step + 1);
        };
        if (splash_ == nullptr) {
            run();
            return;
        }
        splash_->show(splash_->chinese() ? steps_[step].textZh : steps_[step].text, static_cast<int>(step), static_cast<int>(steps_.size()));
        juce::Timer::callAfterDelay(30, run);
    }

    void finish() {
        const double took = juce::Time::getMillisecondCounterHiRes() - started_;
        juce::Logger::writeToLog("Bitlody: started in " + juce::String(juce::roundToInt(took)) + " ms");
        steps_.clear();
        if (window_) Splash::remember(took, *session_);
        if (splash_ != nullptr) {
            splash_->leave();
            juce::Timer::callAfterDelay(400, [this] { splash_.reset(); });
        }
        if (!waiting_.isEmpty()) openSongFrom(std::exchange(waiting_, {}));
    }

    static bool isSong(const juce::String& argument) { return !argument.startsWith("-") && argument.unquoted().endsWithIgnoreCase(".bitlody"); }

    bool openSongFrom(const juce::StringArray& args) {
        for (const auto& a : args) {
            if (!isSong(a)) continue;
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile(a.unquoted());
            const auto open = [this, file] {
                if (const auto r = session_->openSong(file, getCommandLineParameterArray().contains("--no-plugins")); !r) {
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
    std::unique_ptr<Splash> splash_;
    std::vector<Step> steps_;                   // empty once the program has started
    juce::StringArray waiting_;                 // what was opened while it was starting
    double started_ = 0.0;
};

}  // namespace bitlody

START_JUCE_APPLICATION(bitlody::App)
