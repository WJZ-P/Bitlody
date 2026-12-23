// ui_shot: renders the interface to PNG files without a window, a GPU or a sound card, and plays
// scripted input. Used while developing views, for visual tests, and on build servers.
//
//   ui_shot --view main --size 1720x968 --scale 2 --out shot.png
//   ui_shot --view piano_roll --size 1200x420 --song demo.bitlody --script steps.json
//   ui_shot --list
//
// A script is a JSON list of steps, executed in order:
//   {"wait": 0.5}                      run 0.5 s of frames at 60 fps (animations, meters)
//   {"input": {"type":"click",...}}    see InputSimulator::run
//   {"command": "track_add", "params": {...}}
//   {"play": 1.0}                      start playback and run the engine and frames for 1 s of song time
//   {"stop": true}
//   {"theme": "cream"}  {"language": "en"}
//   {"shot": "name.png", "crop": [x, y, w, h], "zoom": 2}
#include "gfx/Image.h"
#include "ui/Frame.h"
#include "ui/Input.h"
#include "ui/Panels.h"
#include "ui/overlay/OverlayLayer.h"

#include <iostream>

using namespace bitlody;

namespace {

#ifdef BITLODY_SHOT_FACTORY
// Built for a single panel: put it on a stage together with the overlay services.
class Stage final : public ui::View {
public:
    explicit Stage(ui::UiContext& context) : View(context), layer_(context, *this), panel_(ui::BITLODY_SHOT_FACTORY(context)) {
        addAndMakeVisible(*panel_);
        layer_.attach();
    }
    void resized() override {
        panel_->setBounds(getLocalBounds());
        layer_.resize();
    }

private:
    ui::OverlayLayer layer_;
    std::unique_ptr<ui::View> panel_;
};
std::unique_ptr<ui::View> create(const std::string&, ui::UiContext& context) { return std::make_unique<Stage>(context); }
#else
std::unique_ptr<ui::View> create(const std::string& name, ui::UiContext& context) { return ui::createPanel(name, context); }
#endif

int fail(const std::string& message) {
    std::cerr << "ui_shot: " << message << "\n";
    return 1;
}

}  // namespace

int main(int argc, char** argv) {
    const juce::StringArray args(argv + 1, argc - 1);
    const juce::ScopedJuceInitialiser_GUI juceInit;
    const auto option = [&](const char* name, const char* fallback) {
        const int i = args.indexOf(name);
        return i >= 0 && i + 1 < args.size() ? args[i + 1].toStdString() : std::string(fallback);
    };
#ifndef BITLODY_SHOT_FACTORY
    if (args.contains("--list")) {
        for (const auto& n : ui::panelNames()) std::cout << n << "\n";
        return 0;
    }
#endif

    SessionOptions options;
    options.openAudioDevice = false;
    options.startServer = false;
    const auto owned = createSession(options);
    Session& session = *owned;
    gfx::Resources resources;
    for (const auto& e : resources.errors) std::cerr << "asset problem: " << e << "\n";
    ui::UiContext context(session, resources);
    context.theme = &ui::findTheme(option("--theme", "slate"));
    const auto speak = [&](const std::string& language) {
        session.settings().set("ui.language", language);        // names of new tracks follow the setting
        context.setLanguage(session.language());
    };
    speak(option("--language", "zh"));

    if (const auto song = option("--song", ""); !song.empty())
        if (auto r = session.openSong(juce::File::getCurrentWorkingDirectory().getChildFile(song)); !r) return fail(r.error().message);

    const auto name = option("--view", "main");
    auto view = create(name, context);
    if (!view) return fail("unknown view \"" + name + "\"; see --list");
    const auto size = juce::StringArray::fromTokens(juce::String(option("--size", "1720x968")), "x", "");
    view->setBounds(0, 0, std::max(8, size[0].getIntValue()), std::max(8, size[1].getIntValue()));
    view->setVisible(true);
    const float scale = juce::jlimit(0.5f, 8.0f, juce::String(option("--scale", "2")).getFloatValue());

    ui::FrameMaker frames(context, *view);
    ui::InputSimulator input(context, *view);
    gfx::DrawList scratch;
    double now = 1.0;
    // One frame of 1/60 s: messages, engine time, animations.
    const auto frame = [&] {
        juce::MessageManager::getInstance()->runDispatchLoopUntil(1);
        if (session.engine().transport().playing) session.engine().pump(static_cast<int>(session.engine().sampleRate() / 60.0));
        now += 1.0 / 60.0;
        frames.make(now, juce::roundToInt(static_cast<float>(view->getWidth()) * scale), juce::roundToInt(static_cast<float>(view->getHeight()) * scale), scale, scratch, true);
    };
    const auto run = [&](double seconds) { for (int i = 0, n = juce::jlimit(0, 3600, juce::roundToInt(seconds * 60.0)); i < n; ++i) frame(); };
    const auto shoot = [&](const std::string& path, const Json& step) {
        frame();
        auto image = ui::renderView(context, *view, scale);
        if (const auto crop = step.find("crop"); crop != step.end()) image = image.cropped(juce::roundToInt(crop->at(0).get<float>() * scale), juce::roundToInt(crop->at(1).get<float>() * scale), juce::roundToInt(crop->at(2).get<float>() * scale), juce::roundToInt(crop->at(3).get<float>() * scale));
        image = image.scaledUp(step.value("zoom", 1));
        if (!gfx::savePng(image, path)) { std::cerr << "cannot write " << path << "\n"; return false; }
        std::cout << path << " " << image.width << "x" << image.height << " quads=" << scratch.quads.size() << " frame=" << juce::String(frames.lastMs(), 2) << "ms\n";
        return true;
    };

    run(0.1);
    if (const auto script = option("--script", ""); !script.empty()) {
        const auto file = juce::File::getCurrentWorkingDirectory().getChildFile(script);
        const Json steps = Json::parse((script.front() == '[' ? juce::String(script) : file.loadFileAsString()).toStdString(), nullptr, false);
        if (!steps.is_array()) return fail("the script must be a JSON list");
        for (const auto& s : steps) {
            if (s.contains("wait")) run(s["wait"].get<double>());
            else if (s.contains("input")) {
                if (auto r = input.run(s["input"], frame); !r) return fail(r.error().message);
                frame();
            } else if (s.contains("command")) {
                CommandContext ctx{session, session.document(), Actor::user()};
                bool finished = false;
                std::string error;
                session.commands().execute(ctx, s["command"].get<std::string>(), s.value("params", Json::object()), [&](CommandResult r) { finished = true; if (!r) error = r.error().message; });
                for (int i = 0; i < 60 * 60 && !finished; ++i) frame();
                if (!error.empty() || !finished) return fail("command " + s["command"].get<std::string>() + ": " + (finished ? error : "timeout"));
                frame();
            } else if (s.contains("play")) { session.engine().play(); run(s["play"].get<double>()); }
            else if (s.contains("stop")) { session.engine().stop(); frame(); }
            else if (s.contains("theme")) { context.theme = &ui::findTheme(s["theme"].get<std::string>()); frame(); }
            else if (s.contains("language")) { speak(s["language"].get<std::string>()); view->resized(); frame(); }
            else if (s.contains("shot")) { if (!shoot(s["shot"].get<std::string>(), s)) return 1; }
            else return fail("unknown step: " + s.dump());
        }
    }
    if (const auto out = option("--out", ""); !out.empty())
        if (!shoot(out, Json::object())) return 1;
    for (const auto& m : resources.sprites.missing()) std::cerr << "missing sprite: " << m << "\n";
    for (const auto& m : resources.icons.missing()) std::cerr << "missing icon: " << m << "\n";
    view.reset();
    return 0;
}
