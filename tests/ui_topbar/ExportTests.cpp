// Export: the job that renders and writes, and the dialog around it.
#include "Rig.h"

#include "core/MidiFile.h"
#include "dsp/Analysis.h"
#include "ui/topbar/ExportDialog.h"
#include "ui/topbar/ExportJob.h"
#include "ui/topbar/ExportView.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <optional>

using namespace bitlody;
using namespace bitlody::testing;
using Catch::Approx;

namespace {

constexpr Tick kBar = kTicksPerBeat * 4;

// A folder of its own for every test, gone afterwards.
struct Folder {
    juce::File file = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("bitlody export test " + juce::Uuid().toString().substring(0, 8));
    Folder() { file.createDirectory(); }
    ~Folder() { file.deleteRecursively(); }
    int files() const { return file.getNumberOfChildFiles(juce::File::findFiles); }
};

AudioData read(const juce::File& file) {
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    REQUIRE(reader != nullptr);
    juce::AudioBuffer<float> buffer(static_cast<int>(reader->numChannels), static_cast<int>(reader->lengthInSamples));
    reader->read(&buffer, 0, buffer.getNumSamples(), 0, true, true);
    AudioData audio = AudioData::silence(buffer.getNumChannels(), buffer.getNumSamples(), reader->sampleRate);
    for (int c = 0; c < buffer.getNumChannels(); ++c) std::copy_n(buffer.getReadPointer(c), buffer.getNumSamples(), audio.channels[static_cast<std::size_t>(c)].begin());
    return audio;
}

ExportResult run(Rig& r, const ExportOrder& order) {
    std::optional<ExportResult> result;
    const auto job = ExportJob::start(r.ui, order, [&](const ExportResult& x) { result = x; });
    CHECK_FALSE(result.has_value());                        // never at once
    REQUIRE(r.waitUntil([&] { return result.has_value(); }));
    CHECK(job->isFinished());
    CHECK(job->progress() == 1.0f);
    return *result;
}

ExportOrder order(const Folder& folder, const juce::String& name, Tick end) {
    ExportOrder o;
    o.file = folder.file.getChildFile(name);
    o.end = end;
    return o;
}

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

struct Dialog {
    Folder folder;
    std::vector<juce::File> revealed;
    juce::File answer;                                      // of the folder chooser
    ExportSystem system() {
        return {[this](const juce::File&, ExportSystem::Answer done) { done(answer); }, [this](const juce::File& f) { revealed.push_back(f); }};
    }
    void open(Rig& r, ExportPage page = ExportPage::audio) {
        r.session->settings().set("export.folder", folder.file.getFullPathName().toStdString());
        showExportDialog(r.ui, page, system());
        r.frames(20);
        REQUIRE(r.shows("export"));
    }
    ExportStrip& strip(Rig& r) { return dynamic_cast<ExportStrip&>(*r.find("export.status")); }
    bool finish(Rig& r) { return r.waitUntil([&] { return strip(r).state() != ExportStrip::State::running; }); }
};

}  // namespace

TEST_CASE("the song as a file") {
    Rig r;
    Folder folder;
    r.addTrack("Lead");
    ExportOrder o = order(folder, "Song.wav", 4 * kBar);
    o.tailSeconds = 4.0;
    const ExportResult result = run(r, o);
    REQUIRE_FALSE(result.error);
    REQUIRE(result.files.size() == 1);
    CHECK(result.files[0].file == o.file);
    CHECK(result.files[0].bytes == o.file.getSize());
    CHECK(result.seconds > 7.5);
    CHECK(result.seconds < 12.1);
    CHECK(result.lufs > -50.0);
    CHECK(result.picture.size() == static_cast<std::size_t>(ExportResult::kColumns));
    CHECK(*std::max_element(result.picture.begin(), result.picture.end()) > 0.01f);

    const AudioData audio = read(o.file);
    CHECK(audio.numChannels() == 2);
    CHECK(audio.sampleRate == 48000.0);
    CHECK(dsp::analyse(audio).integratedLufs == Approx(result.lufs).margin(0.1));

    // A part that is cut exactly, at another rate and in other formats.
    for (const char* format : {"wav16", "flac", "ogg"}) {
        INFO(format);
        ExportOrder part = order(folder, juce::String("Part.") + juce::String(format).substring(0, 4).trimCharactersAtEnd("1"), 2 * kBar);
        part.start = kBar;
        part.format = format;
        part.sampleRate = 44100.0;
        const ExportResult p = run(r, part);
        REQUIRE_FALSE(p.error);
        CHECK(p.seconds == Approx(2.0).margin(0.001));
        CHECK(read(part.file).sampleRate == 44100.0);
    }
}

TEST_CASE("stems: one file per track, also when they have the same name") {
    Rig r;
    Folder folder;
    r.addTrack("Lead");
    r.addTrack("Lead");
    r.addTrack("Bass/Sub");                                 // a name that no file can have
    r.addTrack("Bass:Sub");                                 // without the sign it is the same as the last one
    r.addTrack("LEAD");
    ExportOrder o = order(folder, "Song.wav", 2 * kBar);
    o.stems = true;
    CHECK(ExportJob::fileCount(r.song(), o) == 6);
    const ExportResult result = run(r, o);
    REQUIRE_FALSE(result.error);
    REQUIRE(result.files.size() == 6);
    CHECK(folder.files() == 6);
    CHECK(result.files[0].track.empty());
    for (const auto& f : result.files) {
        INFO(f.file.getFileName().toStdString());
        CHECK(f.file.existsAsFile());
        CHECK(f.file.getFileName().startsWith("Song"));
        CHECK(read(f.file).seconds() == Approx(4.0).margin(0.001));                 // all of them line up
    }
    CHECK(r.song().tracks[0]->name == "Lead");              // the song itself keeps its names

    // Again over the same files: every track still has one of its own.
    o.replace = true;
    const ExportResult again = run(r, o);
    REQUIRE_FALSE(again.error);
    CHECK(again.files.size() == 6);
    CHECK(folder.files() == 6);
}

TEST_CASE("bringing the file to a loudness") {
    Rig r;
    Folder folder;
    r.addTrack("Lead");
    ExportOrder o = order(folder, "Quiet.wav", 4 * kBar);
    o.level = ExportOrder::Level::loudness;
    o.lufs = -30.0;
    const ExportResult quiet = run(r, o);
    REQUIRE_FALSE(quiet.error);
    CHECK(quiet.lufs == Approx(-30.0).margin(0.05));
    CHECK(quiet.warnings.empty());
    CHECK(dsp::analyse(read(quiet.files[0].file)).integratedLufs == Approx(-30.0).margin(0.1));

    // More than there is room for: the peaks decide, and it says so.
    o.file = folder.file.getChildFile("Loud.wav");
    o.lufs = -1.0;
    const ExportResult loud = run(r, o);
    REQUIRE_FALSE(loud.error);
    CHECK(loud.truePeakDb == Approx(ExportOrder::kCeilingDb).margin(0.05));
    REQUIRE(loud.warnings.size() == 1);
    CHECK(contains(loud.warnings[0].en, "limiter"));
    CHECK_FALSE(loud.warnings[0].zh.empty());
    CHECK(dsp::analyse(read(loud.files[0].file)).truePeakDb == Approx(ExportOrder::kCeilingDb).margin(0.1));

    o.file = folder.file.getChildFile("Peak.wav");
    o.level = ExportOrder::Level::peak;
    CHECK(run(r, o).truePeakDb == Approx(ExportOrder::kCeilingDb).margin(0.05));
}

TEST_CASE("what goes wrong is told, and nothing half finished stays behind") {
    Rig r;
    Folder folder;
    const TrackId t = r.addTrack("Lead");

    SECTION("nothing to hear") {
        REQUIRE(r.session->run("track_mute", {{"track", t.str()}, {"on", true}}));
        const ExportResult result = run(r, order(folder, "Silent.wav", kBar));
        REQUIRE_FALSE(result.error);
        CHECK(result.isSilent());
        CHECK(result.warnings.size() == 1);
    }
    SECTION("a file is there already") {
        folder.file.getChildFile("Song.wav").replaceWithText("mine");
        ExportOrder o = order(folder, "Song.wav", kBar);
        const ExportResult result = run(r, o);
        REQUIRE_FALSE(result.error);
        CHECK(result.files[0].file.getFileName() == "Song 2.wav");
        CHECK(folder.file.getChildFile("Song.wav").loadFileAsString() == "mine");
        o.replace = true;
        CHECK(run(r, o).files[0].file.getFileName() == "Song.wav");
        CHECK(folder.file.getChildFile("Song.wav").getSize() > 1000);
        CHECK(folder.files() == 2);
    }
    SECTION("a folder that cannot be") {
        folder.file.getChildFile("file").replaceWithText("x");
        ExportOrder o = order(folder, "Song.wav", kBar);
        o.file = folder.file.getChildFile("file/Song.wav");
        const ExportResult result = run(r, o);
        REQUIRE(result.error);
        CHECK_FALSE(result.isCancelled());
        CHECK(result.files.empty());
    }
    SECTION("cancelled") {
        std::optional<ExportResult> result;
        ExportOrder o = order(folder, "Song.wav", 4 * kBar);
        o.stems = true;
        const auto job = ExportJob::start(r.ui, o, [&](const ExportResult& x) { result = x; });
        job->cancel();
        REQUIRE(r.waitUntil([&] { return result.has_value(); }));
        CHECK(result->isCancelled());
        CHECK(folder.files() == 0);
    }
    SECTION("cancelled while the files are being written") {
        std::optional<ExportResult> result;
        ExportOrder o = order(folder, "Song.wav", 4 * kBar);
        o.stems = true;
        const auto job = ExportJob::start(r.ui, o, [&](const ExportResult& x) { result = x; });
        REQUIRE(r.waitUntil([&] { return job->isWriting() || result.has_value(); }));
        job->cancel();
        REQUIRE(r.waitUntil([&] { return result.has_value(); }));
        if (result->isCancelled()) CHECK(folder.files() == 0);
        else CHECK(folder.files() == 2);                    // it was faster
    }
}

TEST_CASE("the dialog: name, Return, result, show in folder") {
    Rig r;
    Dialog d;
    r.addTrack("Lead");
    REQUIRE(r.session->run("song_info", {{"name", "Night Bus"}}));
    d.open(r);
    CHECK(contains(d.strip(r).detail(), "Night Bus.wav"));
    CHECK(contains(d.strip(r).title(), "0:08"));
    r.type("Demo: 7");                                      // the name is selected; the colon cannot be in a name
    r.frames(1);
    CHECK(contains(d.strip(r).detail(), "Demo 7.wav"));
    r.key("enter");
    CHECK(d.strip(r).state() == ExportStrip::State::running);
    CHECK_FALSE(r.find("export.format")->isEnabled());
    REQUIRE(d.finish(r));
    REQUIRE(d.strip(r).state() == ExportStrip::State::done);
    CHECK(contains(d.strip(r).title(), "LUFS"));
    const juce::File file = d.folder.file.getChildFile("Demo 7.wav");
    CHECK(file.existsAsFile());
    r.frames(60);
    r.click("export.start");
    REQUIRE(d.revealed.size() == 1);
    CHECK(d.revealed[0] == file);

    // Another choice makes it ready for another file; the one that is there is not overwritten without asking.
    r.click("export.again");
    r.frames(2);
    CHECK(d.strip(r).state() == ExportStrip::State::ready);
    REQUIRE(r.shows("export.replace"));
    const auto& note = dynamic_cast<ExportNote&>(*r.find("export.note"));
    REQUIRE(note.lines().size() == 1);
    CHECK(contains(note.lines()[0], "Demo 7 2.wav"));
    r.key("esc");
    r.settle();
    CHECK_FALSE(r.shows("export"));
    CHECK(d.folder.files() == 1);
}

TEST_CASE("the dialog: ranges, and what it remembers") {
    Rig r;
    Dialog d;
    r.addTrack("Lead");
    REQUIRE(r.session->run("loop_set", {{"bars", "2-3"}}));
    d.open(r);
    auto& range = dynamic_cast<RangeChoice&>(*r.find("export.range"));
    CHECK((range.ranges()[0].exists() && range.ranges()[1].exists() && !range.ranges()[2].exists()));
    CHECK(contains(range.ranges()[1].text, "2-3"));
    const RectF at = r.where("export.range");
    r.input->click(at.x + at.w * 0.9f, at.cy());            // nothing is selected in the song
    CHECK(range.index() == 0);
    r.input->click(at.x + at.w * 0.5f, at.cy());
    r.frames(2);
    CHECK(range.index() == 1);
    CHECK(contains(d.strip(r).title(), "0:04"));
    CHECK(contains(d.strip(r).detail(), "(loop)"));         // so that it does not take the name of the song
    CHECK_FALSE(dynamic_cast<Switch&>(*r.find("export.ring")).isOn());

    const RectF format = r.where("export.format");
    r.input->click(format.x + format.w * 0.5f, format.cy());                        // FLAC
    r.frames(2);
    CHECK(contains(d.strip(r).detail(), ".flac"));
    CHECK_FALSE(r.find("export.depth")->isEnabled());
    r.key("enter");
    REQUIRE(d.finish(r));
    REQUIRE(d.strip(r).state() == ExportStrip::State::done);
    CHECK(read(d.folder.file.findChildFiles(juce::File::findFiles, false).getFirst()).seconds() == Approx(4.0).margin(0.001));
    r.key("esc");
    r.settle();

    // The next time everything is as it was, except the range.
    r.addTrack("Pad");
    r.session->editor().clips = {r.song().tracks[0]->clips[0]->id};
    r.session->editor().notify();
    d.open(r);
    CHECK(dynamic_cast<Segmented&>(*r.find("export.format")).index() == 1);
    auto& again = dynamic_cast<RangeChoice&>(*r.find("export.range"));
    CHECK(again.index() == 0);

    // The selected clip is deleted while it is chosen: back to the whole song, which rings out.
    const RectF place = r.where("export.range");
    r.input->click(place.x + place.w * 0.9f, place.cy());
    REQUIRE(again.index() == 2);
    CHECK_FALSE(dynamic_cast<Switch&>(*r.find("export.ring")).isOn());
    REQUIRE(r.doc().edit(EditInfo("Delete clip", Actor::ai("Claude")), [](Project& p) -> Result<void> { p.tracks[0].edit().clips.clear(); return {}; }));
    r.frames(3);
    CHECK(again.index() == 0);
    CHECK(dynamic_cast<Switch&>(*r.find("export.ring")).isOn());
}

TEST_CASE("the dialog: everything can be reached in a low window") {
    for (const int height : {1000, 640, 540, 480}) {
        for (const ExportPage page : {ExportPage::audio, ExportPage::midi}) {
            INFO(height);
            Rig r(1100, height);
            Dialog d;
            r.addTrack("Lead");
            d.open(r, page);
            CHECK(r.where("export.page").y > 0.0f);
            CHECK(r.where("export.start").bottom() < static_cast<float>(height));
            CHECK(r.where("dialog.0").bottom() < static_cast<float>(height));
            CHECK(r.shows("export.picture") == (height >= 640 || page == ExportPage::midi));
        }
    }
}

TEST_CASE("the dialog: another folder") {
    Rig r;
    Dialog d;
    Folder other;
    r.addTrack("Lead");
    d.open(r);
    r.click("export.folder");                               // cancelled: an empty answer
    CHECK(r.session->settings().get("export.folder", std::string()) == d.folder.file.getFullPathName().toStdString());
    d.answer = other.file;
    r.click("export.folder");
    CHECK(r.session->settings().get("export.folder", std::string()) == other.file.getFullPathName().toStdString());
    r.frames(1);
    r.key("enter");
    REQUIRE(d.finish(r));
    CHECK(other.files() == 1);
    CHECK(d.folder.files() == 0);
}

TEST_CASE("the dialog: closing it does not stop the export") {
    Rig r;
    Dialog d;
    r.addTrack("Lead");
    d.open(r);
    r.key("enter");
    r.key("esc");
    REQUIRE(r.waitUntil([&] { return d.folder.files() == 1; }));
    r.settle();
    CHECK_FALSE(r.shows("export"));
}

TEST_CASE("the dialog: cancel, failures and an empty song") {
    Rig r;
    Dialog d;
    d.open(r);
    CHECK_FALSE(r.find("export.start")->isEnabled());
    r.key("enter");
    CHECK(d.strip(r).state() == ExportStrip::State::ready);
    r.key("esc");
    r.settle();

    r.addTrack("Lead");
    d.open(r);
    r.key("enter");
    r.click("export.start");                                // is Cancel now
    REQUIRE(d.finish(r));
    r.frames(1);
    CHECK(d.strip(r).state() == ExportStrip::State::ready);
    CHECK(d.folder.files() == 0);
    CHECK(r.find("export.format")->isEnabled());

    // The folder is a file now.
    d.folder.file.deleteRecursively();
    d.folder.file.replaceWithText("x");
    r.key("enter");
    REQUIRE(d.finish(r));
    CHECK(d.strip(r).state() == ExportStrip::State::failed);
    d.folder.file.deleteFile();
    d.folder.file.createDirectory();
    r.key("enter");                                        // try again
    REQUIRE(d.finish(r));
    CHECK(d.strip(r).state() == ExportStrip::State::done);
}

TEST_CASE("the dialog: MIDI") {
    Rig r;
    Dialog d;
    const TrackId lead = r.addTrack("Lead");
    r.addTrack("Bass");
    r.session->editor().track = lead;
    r.session->editor().notify();
    d.open(r, ExportPage::midi);
    CHECK_FALSE(r.shows("export.range"));
    REQUIRE(r.shows("export.tracks"));
    CHECK(contains(d.strip(r).detail(), ".mid"));
    r.key("enter");
    REQUIRE(d.strip(r).state() == ExportStrip::State::done);
    const auto files = d.folder.file.findChildFiles(juce::File::findFiles, false, "*.mid");
    REQUIRE(files.size() == 1);
    juce::MemoryBlock bytes;
    REQUIRE(files[0].loadFileAsData(bytes));
    const auto midi = midiFileFromBytes({static_cast<const char*>(bytes.getData()), bytes.getSize()});
    REQUIRE(midi);
    CHECK(midi->parts.size() == 2);
    CHECK(midi->parts[0].notes.size() == 16);

    // Only the selected track.
    r.click("export.again");
    r.frames(2);
    const RectF tracks = r.where("export.tracks");
    r.input->click(tracks.x + tracks.w * 0.8f, tracks.cy());
    r.frames(2);
    CHECK(contains(d.strip(r).title(), "1 track"));
    r.key("enter");
    REQUIRE(d.strip(r).state() == ExportStrip::State::done);
    CHECK(d.folder.files() == 2);
}
