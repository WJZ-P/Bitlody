// Real dry render from the waveform selection, edited in the dialog, then one document edit.
#include "Rig.h"

#include "core/Diff.h"

#include <memory>
#include <optional>
#include <utility>

using namespace bitlody;
using namespace bitlody::testing;

TEST_CASE("the waveform editor previews, corrects and writes only the selected audio range") {
    Rig r(1100, 560);
    const auto source = r.open();
    const auto before = r.doc().snapshot();
    const auto steps = r.undoSteps();
    // The first attack can differ from later hits at the render boundary.
    // Compare each velocity with the same attack before editing.
    auto raw = std::make_shared<std::optional<CommandResult>>();
    CommandContext context{*r.session, r.doc(), Actor::user()};
    r.session->commands().execute(context, "transcribe", {{"op", "run"}, {"clip", source.str()}, {"from", 8}, {"to", 12}},
        [raw](CommandResult result) { *raw = std::move(result); });
    REQUIRE(r.waitUntil([&] { return raw->has_value(); }));
    REQUIRE(raw->value());
    const auto& original = raw->value()->data.at("events");
    REQUIRE(original.size() == 4);
    r.drag(r.at(2 * kBar), r.at(3 * kBar));
    r.click(r.at(2 * kBar + kTicksPerBeat), kRight);
    REQUIRE(Rig::item(r.menu(), "Transcribe selection") != nullptr);
    r.choose("Melody without a model...");
    REQUIRE(r.waitUntil([&] { return r.isShown("transcription.preview"); }));
    r.settle();
    r.click("transcription.raise");
    r.click("transcription.softer");
    REQUIRE(r.doc().snapshot() == before);
    SECTION("cancel keeps the audio selection intact") {
        r.click("dialog.0");
        CHECK(r.editor().clip == source);
        CHECK(r.undoSteps() == steps);
        CHECK(r.isShown("audio.part.crop"));
    }
    SECTION("confirmation creates one instrument clip at the source time") {
        r.click("dialog.1");
        REQUIRE(r.song().tracks.size() == 2);
        REQUIRE(r.song().findClip(source));
        REQUIRE(r.editor().clip != source);
        const auto& midi = r.clip();
        CHECK(midi.type == ClipType::midi);
        CHECK(midi.start == 2 * kBar);
        CHECK(midi.end() == 3 * kBar);
        REQUIRE(midi.midi->notes.size() == 4);
        CHECK(midi.midi->notes[0].pitch == 78); // 700 Hz raised one semitone
        CHECK(midi.midi->notes[2].pitch == 77);
        CHECK(midi.midi->notes[0].velocity + 5 == original.at(0).at("velocity").get<int>());
        CHECK(midi.midi->notes[2].velocity == original.at(2).at("velocity").get<int>());
        CHECK(r.undoSteps() == steps + 1);
        REQUIRE(r.doc().undo());
        CHECK(diffProjects(*before, r.song()).empty());
    }
}

TEST_CASE("transcription review can page and remove events before applying") {
    Rig r(1100, 560);
    r.open();
    const auto before = r.doc().snapshot();
    r.click(r.at(2 * kBar), kRight);
    r.choose("Melody without a model...");
    REQUIRE(r.waitUntil([&] { return r.isShown("transcription.preview"); }));
    r.settle();
    r.click("transcription.next");
    r.click("transcription.remove");
    r.click("transcription.previous");
    REQUIRE(r.doc().snapshot() == before);
    r.click("dialog.1");
    REQUIRE(r.clip().midi->notes.size() == 15);
    CHECK(r.clip().midi->notes[8].start == 9 * kTicksPerBeat);
}
