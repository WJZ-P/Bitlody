// What the window does for others: pointing at objects, the limits for AIs, big dialogs, and all of it fast enough.
#include "Rig.h"

#include "core/Edit.h"
#include "ui/Frame.h"
#include "ui/overlay/AiCursor.h"
#include "ui/overlay/CommandPalette.h"
#include "ui/settings/Settings.h"

#include <algorithm>
#include <iostream>

using namespace bitlody;
using namespace bitlody::ui;
using namespace bitlody::ui::test;
using Catch::Approx;

namespace {

CommandResult byAi(Rig& rig, const std::string& command, const Json& params, const std::string& proposal = {}) {
    std::optional<CommandResult> result;
    rig.session->runAs(Actor::ai("Claude Code"), proposal, command, params, [&](CommandResult r) { result = std::move(r); });
    rig.waitUntil([&] { return result.has_value(); });
    return *result;
}

// 100 tracks, 2,000 clips, 50,000 notes
void fill(Session& session) {
    Project p = Project::createEmpty();
    for (int t = 0; t < 100; ++t) {
        edit::NewTrack options;
        options.name = "Track " + std::to_string(t + 1);
        const auto id = edit::addTrack(p, options);
        REQUIRE(id);
        Track* const track = p.editTrack(*id);
        for (int i = 0; i < 20; ++i) {
            Clip clip;
            clip.id = p.makeId<ClipId>();
            clip.name = "Clip";
            clip.start = i * 16 * kTicksPerBeat;
            clip.length = 16 * kTicksPerBeat;
            auto& notes = clip.midi.edit().notes;
            for (int n = 0; n < 25; ++n) {
                Note note;
                note.id = p.makeId<NoteId>();
                note.start = n * kTicksPerBeat / 2;
                note.length = kTicksPerBeat / 2 - 10;
                note.pitch = static_cast<std::uint8_t>(40 + (n * 7 + t) % 40);
                notes.push_back(note);
            }
            track->clips.push_back(std::move(clip));
        }
    }
    session.document().load(std::move(p));
}

}  // namespace

TEST_CASE("the window points to what somebody wants to show") {
    Rig rig;
    const TrackId track = rig.addTrack("Lead");
    const auto added = rig.session->run("device_add", {{"track", track.str()}, {"device", "delay"}});
    REQUIRE(added);
    rig.frames(4);
    REQUIRE(rig.session->ui.reveal);
    const DeviceId device = rig.song().findTrack(track)->devices.back()->id;

    rig.session->ui.reveal(track, {}, device);
    rig.frames(20);
    CHECK(rig.window->dock().shown() == DockTab::devices);
    CHECK(rig.editor().device == device);
    CHECK_FALSE(rig.window->marks().pointed().empty());

    // To something that is gone: nothing happens, and nothing breaks.
    REQUIRE(rig.session->run("track_remove", {{"track", track.str()}}));
    rig.frames();
    rig.session->ui.reveal(track, {}, device);
    rig.frames(30);
}

TEST_CASE("the cursor of an AI is where it works") {
    Rig rig;
    const TrackId track = rig.addTrack("Lead");
    rig.key("f9");                                  // the mixer has a strip for it
    rig.frames();
    auto* const cursor = rig.ui().overlay->aiCursor();
    REQUIRE(cursor != nullptr);
    CHECK_FALSE(cursor->isActive());

    Activity a;
    a.client = "Claude Code";
    a.command = "track_set";
    a.track = track;
    a.running = true;
    const auto id = rig.session->activity().begin(a);
    rig.frames(6);
    CHECK(cursor->isActive());
    CHECK_FALSE(cursor->place().empty());
    const TrackId selected = rig.editor().track;
    rig.session->activity().finish(id, [](Activity& done) { done.running = false; });
    rig.frames(240);
    CHECK_FALSE(cursor->isActive());
    CHECK(rig.editor().track == selected);          // it never moves what the user has selected
}

TEST_CASE("a song that was opened shows its first notes") {
    const juce::ScopedJuceInitialiser_GUI init;
    const juce::File song = juce::File::createTempFile(".bitlody");
    {
        Rig rig;
        const TrackId track = rig.addTrack("Lead");
        REQUIRE(rig.session->run("clip_add", {{"track", track.str()}, {"at", "1"}, {"length", "2 bars"}}));
        REQUIRE(rig.session->run("song_save_as", {{"path", fromJuce(song.getFullPathName())}}));
    }
    Rig rig;
    CHECK_FALSE(rig.editor().track);
    rig.window->files().open(song);
    REQUIRE(rig.song().tracks.size() == 1);
    CHECK(rig.editor().track == rig.song().tracks[0]->id);
    CHECK(rig.editor().clip == rig.song().tracks[0]->clips[0]->id);
    CHECK(rig.editor().clips.empty());              // Del would not delete it
    song.deleteFile();
}

TEST_CASE("an AI may do as much as the settings say") {
    Rig rig;
    rig.addTrack("Mine");
    CHECK(byAi(rig, "track_add", {{"name", "Yours"}}).ok());

    rig.session->settings().set("ai.access", "propose");
    const auto no = byAi(rig, "track_add", {{"name", "Not yet"}});
    REQUIRE_FALSE(no.ok());
    CHECK(no.error().code == "not_allowed");
    CHECK(rig.song().tracks.size() == 2);
    auto& store = rig.session->proposals();
    const std::string id = store.begin("Another one", Actor::ai("Claude Code")).id;
    CHECK(byAi(rig, "track_add", {{"name", "Maybe"}}, id).ok());
    CHECK(rig.song().tracks.size() == 2);
    // The setting has no back doors: not from inside a proposal, not in a list, not with a simulated mouse.
    const std::string open = store.begin("Tricks", Actor::ai("Claude Code")).id;
    CHECK_FALSE(byAi(rig, "settings_set", {{"key", "ai.access"}, {"value", "full"}}, open).ok());
    CHECK_FALSE(byAi(rig, "command_run", {{"commands", Json::array({Json({{"command", "settings_set"}, {"params", {{"key", "ai.access"}, {"value", "full"}}}})})}}, open).ok());
    CHECK_FALSE(byAi(rig, "ui_input", {{"type", "key"}, {"key", "tab"}}).ok());
    CHECK_FALSE(byAi(rig, "proposal_accept", {{"id", id}}).ok());
    CHECK(rig.session->settings().get<std::string>("ai.access", {}) == "propose");
    CHECK(rig.session->proposals().reject(open).ok());
    CHECK(rig.session->run("proposal_accept", {{"id", id}}).ok());
    CHECK(rig.song().tracks.size() == 3);

    rig.session->settings().set("ai.access", "read");
    CHECK_FALSE(byAi(rig, "track_add", {{"name", "No"}}).ok());
    CHECK_FALSE(byAi(rig, "proposal", {{"action", "begin"}, {"title", "No"}}).ok());
    CHECK_FALSE(byAi(rig, "edit_undo", Json::object()).ok());
    CHECK_FALSE(byAi(rig, "settings_set", {{"key", "ai.access"}, {"value", "full"}}).ok());
    CHECK(byAi(rig, "transport_play", Json::object()).ok());
    CHECK(byAi(rig, "transport_stop", Json::object()).ok());
    CHECK(byAi(rig, "app_status", Json::object()).ok());
    // The user is never asked for permission.
    CHECK(rig.session->run("track_add", {{"name", "Mine too"}}).ok());
    CHECK(rig.song().tracks.size() == 4);
}

TEST_CASE("settings open at a page, and again in the right size when the window changes") {
    Rig rig;
    rig.key("ctrl+,");
    rig.frames();
    REQUIRE(rig.find("settings") != nullptr);
    const int wide = rig.find("settings")->getWidth();
    rig.ui().window.onSettings("ai");
    rig.frames();
    CHECK(rig.find("settings.ai") != nullptr);
    CHECK(rig.find("settings.ai")->isVisible());

    rig.window->setBounds(0, 0, 900, 560);
    rig.frames(30);
    rig.messages(20);
    rig.frames();
    REQUIRE(rig.find("settings") != nullptr);
    CHECK(rig.find("settings")->getWidth() < wide);
    CHECK(rig.area("dialog").right() <= 900 + 2 * kShadowRoom);
    CHECK(rig.find("settings.ai")->isVisible());        // still the same page

    // Another language: the title and the buttons of a dialog are made when it opens.
    const juce::Component::SafePointer<View> before(rig.find("settings"));
    rig.context->chinese = true;
    rig.frames(2);
    rig.messages(20);
    rig.frames();
    REQUIRE(rig.find("settings") != nullptr);
    CHECK(rig.find("settings") != before.getComponent());
    CHECK(rig.find("settings.ai")->isVisible());
    rig.key("esc");
    rig.frames();
    CHECK_FALSE(rig.dialogIsOpen());
}

TEST_CASE("the welcome page greets once") {
    const juce::ScopedJuceInitialiser_GUI init;
    const juce::File folder = juce::File::createTempFile("greeting");
    folder.createDirectory();
    {
        Rig rig(1366, 768, folder);
        rig.messages(20);
        rig.frames();
        CHECK(rig.find("welcome") != nullptr);
        rig.key("esc");
        rig.frames();
        CHECK(rig.find("welcome") == nullptr);
        rig.ui().window.onWelcome();                // and whenever somebody asks for it
        rig.frames();
        CHECK(rig.find("welcome") != nullptr);
    }
    {
        Rig rig(1366, 768, folder);
        rig.messages(20);
        rig.frames();
        CHECK(rig.find("welcome") == nullptr);
    }
    folder.deleteRecursively();
}

TEST_CASE("the command palette knows what only the window can do") {
    const juce::ScopedJuceInitialiser_GUI init;
    Rig rig;
    PaletteOffer offer;
    dynamic_cast<OverlayView&>(*rig.ui().overlay).paletteOpening(offer);
    const auto find = [&](const std::string& id) {
        const auto it = std::find_if(offer.items.begin(), offer.items.end(), [&](const PaletteItem& i) { return i.id == id; });
        REQUIRE(it != offer.items.end());
        return *it;
    };
    find("window:import").run(Json::object());
    REQUIRE(rig.asked.size() == 1);
    CHECK(rig.asked[0].question.kind == SongFiles::Question::Kind::import);
    find("settings:ai").run(Json::object());
    rig.frames();
    CHECK(rig.find("settings.ai") != nullptr);
    rig.key("esc");
    rig.frames();
    REQUIRE(offer.askAi);
    rig.editor().aiPanelOpen = false;
    rig.editor().notify();
    offer.askAi("make it brighter");                // a sentence that is no command
    CHECK(rig.editor().aiPanelOpen);
}

TEST_CASE("the window is fast with a large song") {
    Rig rig(1720, 968, {}, fill);
    REQUIRE(rig.song().tracks.size() == 100);
    FrameMaker maker(rig.ui(), *rig.window);
    gfx::DrawList list;
    double now = 1.0;
    const auto cost = [&](const char* what, const std::function<void(int)>& before) {
        double best = 1e9;
        for (int i = 0; i < 80; ++i) {
            before(i);
            maker.make(now += 1.0 / 60.0, 1720, 968, 1.0f, list, true);
            best = std::min(best, maker.lastMs());
        }
        std::cout << "  " << what << ": " << best << " ms" << std::endl;
        return best;
    };
    cost("everything in the window", [](int) {});

    // What the window needs for itself: only the panels are left out.
    for (auto* child : rig.window->getChildren())
        if (auto* v = dynamic_cast<View*>(child); v != nullptr && v != &rig.window->dock() && v->id != "overlay" && !v->id.empty() && v->id.find("divider") == std::string::npos) v->setVisible(false);
    if (View* p = rig.window->dock().panel()) p->setVisible(false);
    CHECK(cost("the window without its panels", [](int) {}) < 1.5);
    CHECK(cost("changes of the selection", [&](int i) {
        rig.editor().track = rig.song().tracks[static_cast<std::size_t>(i)]->id;
        rig.editor().notify();
    }) < 1.5);
}
