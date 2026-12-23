// Pictures for people of states that need more than a mouse: AIs at work, proposals, a full history. Not part of
// the normal run:
//
//     BITLODY_SHEETS=/tmp/sheets test_ui_topbar "[.sheet]"
#include "Rig.h"

#include "ui/topbar/ExportDialog.h"
#include "ui/topbar/ExportParts.h"

#include <cmath>
#include <cstdlib>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

struct Studio {
    Rig r;
    std::string prefix;
    float scale = 1.0f;
    explicit Studio(int width = 1720, int height = 700) : r(width, height) {
        if (const char* const theme = std::getenv("BITLODY_THEME")) r.ui.theme = &findTheme(theme);
        if (const char* const language = std::getenv("BITLODY_LANGUAGE")) r.ui.chinese = std::string(language) != "en";
        if (const char* const zoom = std::getenv("BITLODY_SCALE")) scale = static_cast<float>(std::atof(zoom));
        r.frames(5);
    }
    void save(const std::string& name) {
        const char* const folder = std::getenv("BITLODY_SHEETS");
        if (folder == nullptr) return;
        r.frames(1);
        REQUIRE(gfx::savePng(renderView(r.ui, r.root, scale), std::string(folder) + "/" + name + ".png"));
    }
    void edit(const std::string& label, const Actor& actor, const std::function<void(Project&)>& fn) {
        REQUIRE(r.doc().edit(EditInfo(label, actor), [&](Project& p) -> Result<void> { fn(p); return {}; }));
        r.doc().endGesture();
    }
};

}  // namespace

TEST_CASE("pictures: AIs in the bar", "[.sheet]") {
    Studio s;
    const Actor claude = Actor::ai("Claude Code"), codex = Actor::ai("Codex");
    s.r.addTrack("Lead");
    s.r.addTrack("Bass");
    s.edit("Change tempo", Actor::user(), [](Project& p) { p.tempo.front().bpm = 124.0; });
    s.edit("Write notes", claude, [](Project& p) { p.name = "a"; });
    s.edit("Add track \"Pad\"", claude, [](Project& p) { p.name = "b"; });
    s.edit("Move clip", Actor::user(), [](Project& p) { p.name = "c"; });
    s.edit("Mix the drums", codex, [](Project& p) { p.name = "d"; });
    s.edit("Change key", claude, [](Project& p) { p.key = {9, "minor"}; p.tempo.front().bpm = 98.0; p.meters.front() = {0, 6, 8}; });
    s.r.frames(4);
    s.save("ai-changed");
    s.r.settle();
    s.r.click("topbar.history");
    s.r.frames(40);
    s.r.key("down");
    s.r.key("down");
    s.r.frames(30);
    s.save("history");
    s.r.key("esc");
    s.r.settle();

    Activity a;
    a.client = "Claude Code";
    a.command = "notes_write";
    a.title = s.r.ui.chinese ? "给 Bass 写 8 小节" : "Write 8 bars for Bass";
    a.running = true;
    s.r.session->activity().begin(a);
    s.r.frames(40);
    s.save("ai-works");
}

TEST_CASE("pictures: count-in, recording, clipping, trouble", "[.sheet]") {
    Studio s;
    const TrackId voice = s.r.addTrack("Voice");
    s.r.addTrack("Lead");
    REQUIRE(s.r.session->run("track_arm", {{"track", voice.str()}, {"on", true}}));
    REQUIRE(s.r.session->run("metronome_toggle", {{"on", true}, {"count_in", 1}}));
    REQUIRE(s.r.session->run("transport_record"));
    s.r.play(0.08);
    s.save("count-1");
    s.r.play(0.6);
    s.save("count-2");
    s.r.play(2.6);
    s.save("recording");
    REQUIRE(s.r.session->run("transport_stop"));
    s.r.play(0.2);
    float level = 1.2f;
    s.r.bar->soundSource().level = [&level] { return MeterReading{level, level * 0.9f, level * 0.3f, level * 0.3f}; };
    s.r.bar->soundSource().load = [] { return 0.94; };
    int dropouts = 0;
    s.r.bar->soundSource().dropouts = [&dropouts] { return dropouts; };
    dropouts = 4;
    for (int i = 0; i < 12; ++i) s.r.bar->poll();
    s.r.frames(6);
    s.save("clipping");
    level = 0.5f;
    s.r.bar->soundSource().problem = [] { return std::string("The sound card was unplugged."); };
    for (int i = 0; i < 12; ++i) s.r.bar->poll();
    s.r.frames(60);
    s.save("no-audio");
}

TEST_CASE("pictures: a proposal in the bar", "[.sheet]") {
    Studio s;
    s.r.addTrack("Lead");
    s.r.session->editor().aiPanelOpen = false;
    s.r.session->editor().notify();
    Proposal& begun = s.r.session->proposals().begin("Slower and in F# minor", Actor::ai("Claude Code"));
    REQUIRE(begun.doc->edit(EditInfo("Slower", Actor::ai("Claude Code")), [](Project& p) -> Result<void> {
        p.tempo.front().bpm = 92.5;
        p.key = {6, "minor"};
        p.meters.front() = {0, 3, 4};
        return {};
    }));
    begun.state = Proposal::State::ready;
    s.r.session->proposals().touched(begun);
    s.r.frames(40);
    s.save("proposal");
}

TEST_CASE("pictures: the export dialog", "[.sheet]") {
    Studio s(1280, 720);
    const juce::File folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("Bitlody pictures");
    folder.deleteRecursively();
    folder.createDirectory();
    for (const char* name : {"Kick", "Snare", "Bass", "Lead", "Pad"}) s.r.addTrack(name);
    s.edit("Arrange", Actor::user(), [](Project& p) {
        int row = 0;
        for (auto& t : p.tracks) {
            const Cow<Clip> first = t->clips.front();
            for (int i = 1; i < 6; ++i) {
                if ((i * 7 + row * 3) % 5 == 0) continue;
                Cow<Clip> c = first;
                c.edit().id = p.makeId<ClipId>();
                c.edit().start = i * 16 * kTicksPerBeat;
                t.edit().clips.push_back(c);
            }
            t.edit().color = row++ * 3;
        }
        p.name = "Night Bus";
        p.loop = {true, 32 * kTicksPerBeat, 64 * kTicksPerBeat};
    });
    s.r.session->settings().set("export.folder", folder.getFullPathName().toStdString());
    showExportDialog(s.r.ui, ExportPage::audio, {{}, [](const juce::File&) {}});
    s.r.frames(40);
    s.save("export-ready");
    const auto& strip = dynamic_cast<ExportStrip&>(*s.r.find("export.status"));
    s.r.key("enter");
    s.r.waitUntil([&] { return s.r.frames(1), strip.state() != ExportStrip::State::running || strip.title().find("4") != std::string::npos; });
    s.save("export-running");
    REQUIRE(s.r.waitUntil([&] { return strip.state() != ExportStrip::State::running; }));
    s.r.frames(12);
    s.save("export-growing");
    s.r.frames(60);
    s.save("export-done");
    const RectF range = s.r.where("export.range");
    s.r.input->click(range.x + range.w * 0.5f, range.cy());
    s.r.frames(40);
    s.save("export-loop");
    s.r.key("esc");
    s.r.settle();
    showExportDialog(s.r.ui, ExportPage::midi, {{}, [](const juce::File&) {}});
    s.r.frames(40);
    s.save("export-midi");
    folder.deleteRecursively();
}

TEST_CASE("pictures: the export dialog when things are not simple", "[.sheet]") {
    Studio s(1280, 720);
    const juce::File folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("Bitlody pictures");
    folder.deleteRecursively();
    folder.createDirectory();
    for (const char* name : {"Kick", "Snare", "Bass"}) s.r.addTrack(name);
    s.edit("Arrange", Actor::user(), [](Project& p) {
        int row = 0;
        for (auto& t : p.tracks) t.edit().color = row++ * 5;
        p.name = "Night Bus";
    });
    folder.getChildFile("Night Bus.wav").replaceWithText("something else");
    auto& settings = s.r.session->settings();
    settings.set("export.folder", folder.getFullPathName().toStdString());
    settings.set("export.stems", true);
    settings.set("export.level", "club");
    showExportDialog(s.r.ui, ExportPage::audio, {{}, [](const juce::File&) {}});
    s.r.frames(40);
    s.save("export-exists");
    s.r.click("export.replace");
    s.r.frames(30);
    s.save("export-replace");
    const auto& strip = dynamic_cast<ExportStrip&>(*s.r.find("export.status"));
    s.r.key("enter");
    REQUIRE(s.r.waitUntil([&] { return strip.state() != ExportStrip::State::running; }));
    s.r.frames(60);
    s.save("export-level");
    s.r.key("esc");
    s.r.settle();

    // Far too loud, and nobody asked for another level.
    s.edit("Louder", Actor::user(), [](Project& p) {
        for (auto& t : p.tracks) t.edit().volumeDb = 12.0;
    });
    settings.set("export.level", "as_is");
    showExportDialog(s.r.ui, ExportPage::audio, {{}, [](const juce::File&) {}});
    s.r.frames(40);
    s.r.key("enter");
    REQUIRE(s.r.waitUntil([&] { return dynamic_cast<ExportStrip&>(*s.r.find("export.status")).state() == ExportStrip::State::done; }));
    s.r.frames(60);
    s.save("export-warning");
    s.r.key("esc");
    s.r.settle();

    // The folder has gone, and a file is in its place.
    showExportDialog(s.r.ui, ExportPage::audio, {{}, [](const juce::File&) {}});
    s.r.frames(40);
    folder.deleteRecursively();
    folder.replaceWithText("no folder");
    s.r.key("enter");
    REQUIRE(s.r.waitUntil([&] { return dynamic_cast<ExportStrip&>(*s.r.find("export.status")).state() == ExportStrip::State::failed; }));
    s.r.frames(60);
    s.save("export-failed");
    folder.deleteFile();
}

TEST_CASE("pictures: values being typed and pointed at", "[.sheet]") {
    Studio s;
    s.r.addTrack("Lead");
    s.r.click("display.tempo", {}, 2);
    s.r.frames(20);
    s.save("typing");
    s.r.type("fast");
    s.r.key("enter");
    s.r.frames(5);
    s.save("typing-wrong");
    s.r.key("esc");
    s.r.frames(5);
    s.r.hover("topbar.mixer");
    s.r.frames(30);
    s.save("hover-mixer");
    s.r.hover("display.tempo");
    s.r.frames(30);
    s.save("hover-tempo");
    double load = 0.1;
    s.r.bar->soundSource().load = [&load] { return load; };
    for (int i = 0; i < 600; ++i) {
        load = 0.25 + 0.2 * std::sin(i * 0.05) + (i > 420 && i < 480 ? 0.45 : 0.0);
        s.r.bar->poll();
    }
    s.r.click("engine.cpu");
    s.r.frames(30);
    s.save("performance");
}
