#pragma once
// The browser in a small window, with a complete session, a settings folder of its own and made-up sounds.
#include "api/Session.h"
#include "host/PluginCatalog.h"
#include "ui/Frame.h"
#include "ui/Input.h"
#include "ui/Panels.h"
#include "ui/browser/BrowserTree.h"
#include "ui/browser/Entry.h"
#include "ui/controls/TextField.h"
#include "ui/overlay/OverlayLayer.h"
#include "ui/overlay/Shortcuts.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>

#include <catch_amalgamated.hpp>

#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::testing {

using namespace bitlody::ui;
using browser::BrowserTree;

inline gfx::Resources& resources() {
    static gfx::Resources r;
    return r;
}

// A folder that is gone afterwards.
struct TempFolder {
    juce::File file = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("bitlody-browser-test-" + juce::Uuid().toString());
    TempFolder() { REQUIRE(file.createDirectory()); }
    ~TempFolder() { file.deleteRecursively(); }
    juce::File at(const std::string& path) const { return file.getChildFile(toJuce(path)); }
};

inline void writeTone(const juce::File& file, double seconds, double hertz = 220.0) {
    REQUIRE(file.getParentDirectory().createDirectory());
    constexpr double kRate = 44100.0;
    juce::AudioBuffer<float> sound(1, static_cast<int>(seconds * kRate));
    for (int i = 0; i < sound.getNumSamples(); ++i) sound.setSample(0, i, 0.5f * static_cast<float>(std::sin(i * hertz * 6.283185307179586 / kRate)));
    std::unique_ptr<juce::OutputStream> out = std::make_unique<juce::FileOutputStream>(file);
    const auto writer = juce::WavAudioFormat().createWriterFor(out, juce::AudioFormatWriterOptions().withSampleRate(kRate).withNumChannels(1).withBitsPerSample(16));
    REQUIRE(writer != nullptr);
    REQUIRE(writer->writeFromAudioSampleBuffer(sound, 0, sound.getNumSamples()));
}

inline void writeMidi(const juce::File& file) {
    juce::MidiMessageSequence notes;
    for (int i = 0; i < 8; ++i) {
        notes.addEvent(juce::MidiMessage::noteOn(1, 60 + i, static_cast<juce::uint8>(90)), i * 480.0);
        notes.addEvent(juce::MidiMessage::noteOff(1, 60 + i), i * 480.0 + 400.0);
    }
    juce::MidiFile midi;
    midi.setTicksPerQuarterNote(480);
    midi.addTrack(notes);
    REQUIRE(file.getParentDirectory().createDirectory());
    juce::FileOutputStream out(file);
    REQUIRE(midi.writeTo(out));
}

// What the plug-in host remembers about scanned plug-ins, so that some seem to be installed.
inline void pretendPlugins(const juce::File& settings) {
    host::PluginCatalog catalog;
    std::vector<host::ScannedFile> files;
    const auto add = [&](const char* name, const char* maker, bool instrument) {
        host::ScannedPlugin p;
        p.description.name = p.description.descriptiveName = name;
        p.description.manufacturerName = maker;
        p.description.pluginFormatName = "VST3";
        p.description.category = instrument ? "Instrument|Synth" : "Fx|Delay";
        p.description.fileOrIdentifier = settings.getChildFile(juce::String(name) + ".vst3").getFullPathName();
        p.description.isInstrument = instrument;
        p.description.uniqueId = p.description.deprecatedUid = static_cast<int>(files.size()) + 7;
        files.push_back({"VST3", fromJuce(p.description.fileOrIdentifier), 1, {}, {p}});
    };
    add("Surge XT", "Surge Synth Team", true);
    add("Vital", "Matt Tytel", true);
    add("Dexed", "Digital Suburban", true);
    add("Valhalla Delay", "Valhalla DSP", false);
    files.push_back({"VST3", "/Plugins/Broken Reverb.vst3", 1, "crashed while it was loaded", {}});
    catalog.put(std::move(files));
    const auto text = prettyJson(catalog.toJson());
    REQUIRE(settings.getChildFile("plugins.json").replaceWithData(text.data(), text.size()));
}

struct Rig {
    juce::ScopedJuceInitialiser_GUI init;
    TempFolder settings;
    std::unique_ptr<Session> session;
    std::unique_ptr<UiContext> context;
    UiContext& ui;
    View root;
    std::unique_ptr<OverlayLayer> overlay;
    InputSimulator input;
    std::unique_ptr<View> panel;
    FrameMaker frames;
    gfx::DrawList list;
    double now = 1.0;

    explicit Rig(bool plugins = false, int height = 640, const char* scanner = nullptr)
        : session([&] {
              if (plugins) pretendPlugins(settings.file);
              SessionOptions o;
              o.openAudioDevice = false;
              o.startServer = false;
              o.settingsDir = settings.file;
              if (scanner != nullptr) {          // a script that plays the program which looks at plug-ins
                  o.scannerProgram = settings.at("scanner.sh");
                  REQUIRE(o.scannerProgram.replaceWithText(scanner, false, false, "\n"));
                  REQUIRE(o.scannerProgram.setExecutePermission(true));
              }
              return createSession(o);
          }()),
          context(std::make_unique<UiContext>(*session, resources())), ui(*context), root(ui), overlay(std::make_unique<OverlayLayer>(ui, root)), input(ui, root), frames(ui, root) {
        ui.chinese = false;
        session->settings().set("ui.language", "en");
        root.setBounds(0, 0, 600, height);
        root.setVisible(true);
        makePanel();
    }
    ~Rig() {
        panel.reset();
        overlay.reset();
    }
    void makePanel() {
        panel = createBrowser(ui);
        root.addAndMakeVisible(*panel);
        panel->setBounds(0, 0, 232, root.getHeight());
        overlay->attach();
        overlay->resize();
        run(3);
    }

    Document& doc() { return session->document(); }
    void frame() {
        now += 1.0 / 60.0;
        frames.make(now, root.getWidth(), root.getHeight(), 1.0f, list, true);
    }
    void run(int count = 30) { for (int i = 0; i < count; ++i) frame(); }
    // For what other threads do.
    bool waitUntil(const std::function<bool()>& there, int most = 1500) {
        for (int i = 0; i < most && !there(); ++i) {
            juce::MessageManager::getInstance()->runDispatchLoopUntil(5);
            frame();
        }
        return there();
    }

    BrowserTree& tree(const std::string& name) {
        auto* t = dynamic_cast<BrowserTree*>(input.findById("browser." + name));
        INFO(name);
        REQUIRE(t != nullptr);
        return *t;
    }
    void openTab(int index) {
        const auto tabs = view("browser.tabs").areaIn(root);
        input.click(tabs.x + tabs.w * (static_cast<float>(index) + 0.5f) / 7.0f, tabs.cy());
        run(20);
    }
    View& view(const std::string& id) {
        auto* v = input.findById(id);
        INFO(id);
        REQUIRE(v != nullptr);
        return *v;
    }
    bool isShown(const std::string& id) { return input.findById(id) != nullptr; }

    struct Point { float x, y; };
    Point at(BrowserTree& tree, const std::string& key) {
        INFO(key);
        const int row = tree.rowOf(key);
        REQUIRE(row >= 0);
        tree.reveal(row, false);
        run(2);
        const RectF origin = tree.areaIn(root), area = tree.rowArea(row);
        return {origin.x + area.x + 90.0f, origin.y + area.cy()};
    }
    void click(BrowserTree& tree, const std::string& key, int clicks = 1) {
        const auto p = at(tree, key);
        input.click(p.x, p.y, {}, clicks);
        run(3);
    }
    void press(int key) {
        input.key(juce::KeyPress(key));
        run(3);
    }
    bool shortcut(const std::string& description) {
        const bool used = input.run({{"type", "key"}, {"key", description}}).ok();
        run(3);
        return used;
    }
    void type(const std::string& text) {
        input.click(view("browser.search").areaIn(root).cx(), view("browser.search").areaIn(root).cy());
        input.type(text);
        run(3);
    }
    std::string text(BrowserTree& tree, const std::string& key) { return tree.itemAt(tree.rowOf(key)).row.text; }

    // What the panel does with an action of the shortcut table.
    bool act(const std::string& action) {
        const auto fn = dynamic_cast<ShortcutTarget&>(*panel).actionFor(action);
        if (fn) fn();
        run(3);
        return fn != nullptr;
    }
};

// Takes everything and remembers what came.
struct Catcher final : View, DropTarget {
    using View::View;
    bool canDrop(const DragItem&, float, float) override { return true; }
    void drop(const DragItem& item, float, float) override {
        got.push_back(item);
        if (then) then();
    }
    std::vector<DragItem> got;
    std::function<void()> then;
};

inline std::string preset(const char* device, const char* name) { return browser::Entry{browser::Entry::Kind::preset, device, name}.key(); }
inline std::string fileKey(const juce::File& f) { return browser::Entry{browser::Entry::Kind::file, fromJuce(f.getFullPathName()), {}}.key(); }
inline std::string folderKey(const juce::File& f) { return browser::Entry{browser::Entry::Kind::folder, fromJuce(f.getFullPathName()), {}}.key(); }

}  // namespace bitlody::testing
