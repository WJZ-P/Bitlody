// The song file: one archive with the song and its audio.
#include "api/Archive.h"
#include "api/Session.h"
#include "api/SongFile.h"
#include "core/ProjectJson.h"
#include "engine/Engine.h"

#include <juce_events/juce_events.h>

#include <catch_amalgamated.hpp>

#include <cmath>
#include <memory>
#include <string>
#include <vector>

using namespace bitlody;

namespace {

struct Folder {
    juce::File file = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("bitlody-songfile-" + juce::Uuid().toString());
    Folder() { file.createDirectory(); }
    ~Folder() { file.deleteRecursively(); }
    juce::File operator[](const char* name) const { return file.getChildFile(juce::String::fromUTF8(name)); }
};

// Adding instead of rewriting, already for small files.
struct AlwaysAdd {
    std::int64_t before = SongFile::rewriteBelow;
    AlwaysAdd() { SongFile::rewriteBelow = 1; }
    ~AlwaysAdd() { SongFile::rewriteBelow = before; }
};

juce::File wave(const Folder& folder, const char* name, int bytes, char seed) {
    std::string data(static_cast<std::size_t>(bytes), '\0');
    for (std::size_t i = 0; i < data.size(); ++i) data[i] = static_cast<char>((i * 31 + static_cast<std::size_t>(seed)) & 0xff);
    const auto file = folder[name];
    file.replaceWithData(data.data(), data.size());
    return file;
}

Project named(const std::string& name) {
    Project p = Project::createEmpty();
    p.name = name;
    return p;
}

std::string nameIn(const juce::File& file) {
    const auto j = SongFile::readSong(file);
    return j ? j->value("name", "") : "error: " + j.error().code;
}

std::string bytesOf(const juce::File& file) {
    juce::MemoryBlock data;
    file.loadFileAsData(data);
    return {static_cast<const char*>(data.getData()), data.getSize()};
}

AudioData tone(double seconds) {
    AudioData a;
    a.sampleRate = 48000.0;
    a.channels.resize(1);
    for (int i = 0; i < static_cast<int>(seconds * a.sampleRate); ++i) a.channels[0].push_back(static_cast<float>(0.5 * std::sin(i * 0.05)));
    return a;
}

struct App {
    juce::ScopedJuceInitialiser_GUI init;
    Session session;
    explicit App(const juce::File& settings = {}) : session(options(settings)) {}
    static SessionOptions options(const juce::File& settings) {
        SessionOptions o;
        o.settingsDir = settings;
        o.openAudioDevice = o.startServer = false;
        return o;
    }
};

}  // namespace

TEST_CASE("a song and its audio travel in one file", "[songfile]") {
    const Folder folder;
    const auto file = folder["夏夜.bitlody"];
    const auto audio = wave(folder, "鼓-1a2b3c.wav", 100000, 3);
    REQUIRE(SongFile::write(file, named("夏夜"), {{"鼓-1a2b3c.wav", audio}, {"missing.wav", folder["missing.wav"]}}));

    CHECK(SongFile::isContainer(file));
    CHECK(nameIn(file) == "夏夜");
    // Programs recognise it by its first bytes.
    CHECK(bytesOf(file).substr(30, 34) == "mimetypeapplication/x-bitlody-song");
    const auto info = SongFile::readInfo(file);
    REQUIRE(info);
    CHECK((*info)["name"] == "夏夜");
    CHECK((*info)["bpm"].is_number());

    // Another program reads it as an ordinary ZIP file.
    juce::ZipFile zip(file);
    REQUIRE(zip.getNumEntries() == 4);
    for (const char* name : {"mimetype", "info.json", "song.json"}) CHECK(zip.getIndexOfFileName(name) >= 0);
    const std::unique_ptr<juce::InputStream> in(zip.createStreamForEntry(zip.getIndexOfFileName(juce::String::fromUTF8("media/鼓-1a2b3c.wav"))));
    REQUIRE(in != nullptr);
    juce::MemoryBlock same;
    in->readIntoMemoryBlock(same);
    CHECK(std::string(static_cast<const char*>(same.getData()), same.getSize()) == bytesOf(audio));

    const auto out = folder["out"];
    REQUIRE(out.createDirectory());
    REQUIRE(SongFile::extractMedia(file, out));
    CHECK(bytesOf(out.getChildFile(juce::String::fromUTF8("鼓-1a2b3c.wav"))) == bytesOf(audio));
}

TEST_CASE("saving a song with much audio only adds what is new", "[songfile]") {
    const AlwaysAdd always;
    const Folder folder;
    const auto file = folder["long.bitlody"];
    const auto one = wave(folder, "one.wav", 300000, 1), two = wave(folder, "two.wav", 200000, 2);
    REQUIRE(SongFile::write(file, named("First"), {{"one.wav", one}}));
    const auto first = bytesOf(file);
    REQUIRE(SongFile::write(file, named("Second"), {{"one.wav", one}, {"two.wav", two}}));
    const auto second = bytesOf(file);
    CHECK(second.size() < first.size() + 210000);
    CHECK(second.compare(0, first.size(), first) == 0);         // nothing that was there was touched
    CHECK(nameIn(file) == "Second");
    CHECK(juce::ZipFile(file).getNumEntries() == 5);

    SECTION("an interrupted save leaves the song from before") {
        for (const std::size_t length : {first.size() + 1, first.size() + 17, first.size() + 100000, first.size() + 200500, second.size() - 30, second.size() - 1}) {
            INFO(length);
            REQUIRE(file.replaceWithData(second.data(), length));
            CHECK(nameIn(file) == "First");
            const auto archive = ArchiveReader::open(file);
            REQUIRE(archive);
            CHECK(archive->wasRepaired());
        }
        // The next save tidies up.
        REQUIRE(SongFile::write(file, named("Third"), {{"one.wav", one}, {"two.wav", two}}));
        CHECK(nameIn(file) == "Third");
        CHECK_FALSE(ArchiveReader::open(file)->wasRepaired());
        CHECK(file.getSize() < static_cast<juce::int64>(second.size()) + 2000);
    }
    SECTION("what is not needed any more goes when it becomes too much") {
        REQUIRE(SongFile::write(file, named("Third"), {{"two.wav", two}}));
        CHECK(file.getSize() < 210000);
        CHECK(nameIn(file) == "Third");
        CHECK(juce::ZipFile(file).getIndexOfFileName("media/one.wav") < 0);
    }
    SECTION("many saves do not make the file grow without end") {
        for (int i = 0; i < 300; ++i) REQUIRE(SongFile::write(file, named("Save " + std::to_string(i)), {{"one.wav", one}, {"two.wav", two}}));
        CHECK(nameIn(file) == "Save 299");
        CHECK(file.getSize() < 640000);
    }
    SECTION("a recording that disappeared from the disk is still in the file") {
        const auto kept = bytesOf(two);
        REQUIRE(two.deleteFile());
        REQUIRE(SongFile::write(file, named("Third"), {{"one.wav", one}, {"two.wav", two}}));
        SongFile::rewriteBelow = std::int64_t{1} << 40;         // also when everything is written anew
        REQUIRE(SongFile::write(file, named("Fourth"), {{"one.wav", one}, {"two.wav", two}}));
        const auto out = folder["out"];
        REQUIRE(out.createDirectory());
        REQUIRE(SongFile::extractMedia(file, out));
        CHECK(bytesOf(out.getChildFile("two.wav")) == kept);
    }
}

TEST_CASE("files that are not songs, or not ours to read", "[songfile]") {
    const Folder folder;
    const auto file = folder["x.bitlody"];
    REQUIRE(SongFile::write(file, named("Good"), {}));
    const auto good = bytesOf(file);

    file.replaceWithText("PK\3\4 this is not an archive at all, only its first letters are");
    CHECK(nameIn(file) == "error: bad_file");
    file.replaceWithText("");
    CHECK(nameIn(file) == "error: bad_file");
    // Every shorter version of the file says what is wrong and never crashes.
    for (std::size_t n = 0; n < good.size(); n += 7) {
        file.replaceWithData(good.data(), n);
        CHECK(nameIn(file).rfind("error", 0) == 0);
    }
    // So does one with a wrong byte: it is found by the checksum or does not matter.
    for (std::size_t n = 0; n < good.size(); n += 5) {
        auto bad = good;
        bad[n] = static_cast<char>(bad[n] ^ 0x55);
        file.replaceWithData(bad.data(), bad.size());
        const auto name = nameIn(file);
        CHECK((name == "Good" || name.rfind("error", 0) == 0));
    }

    const auto write = [&](const std::string& info, const char* media) {
        file.deleteFile();
        juce::FileOutputStream out(file);
        ArchiveWriter writer(out);
        REQUIRE(writer.add("info.json", info, true));
        REQUIRE(writer.add("song.json", prettyJson(projectToJson(named("Other"))), true));
        REQUIRE(writer.add(media, "RIFF", false));
        REQUIRE(writer.finish());
    };
    write(R"({"format":"bitlody-song","container":99})", "media/a.wav");
    CHECK(nameIn(file) == "error: newer_file");
    write(R"({"format":"something-else"})", "media/a.wav");
    CHECK(nameIn(file) == "error: bad_file");
    write("[1,2]", "media/a.wav");
    CHECK(nameIn(file) == "error: bad_file");

    // Names must not lead out of the folder.
    const auto out = folder["deep"].getChildFile("out");
    REQUIRE(out.createDirectory());
    for (const char* name : {"media/../../evil.wav", "media/..\\evil.wav", "media/C:evil.wav", "media/..", "media/"}) {
        write(R"({"format":"bitlody-song","container":1})", name);
        CHECK(SongFile::extractMedia(file, out));
        CHECK(out.getNumberOfChildFiles(juce::File::findFilesAndDirectories) == 0);
        CHECK_FALSE(folder["evil.wav"].exists());
        CHECK_FALSE(folder["deep"].getChildFile("evil.wav").exists());
    }
}

TEST_CASE("a saved song plays on another computer", "[songfile]") {
    const Folder folder;
    const auto here = folder["here"].getChildFile("Song.bitlody"), there = folder["there"].getChildFile("Renamed.bitlody");
    std::string sample;
    {
        App app(folder["settings"]);
        const auto media = app.session.engine().media().store(tone(0.5), "Tone");
        REQUIRE(media);
        sample = media->file;
        REQUIRE(app.session.document().edit(EditInfo("Audio"), [&](Project& p) -> Result<void> {
            Media m = *media;
            m.id = p.makeId<MediaId>();
            p.media.push_back(m);
            return {};
        }));
        REQUIRE(app.session.saveSong(here));
        CHECK(here.getParentDirectory().getNumberOfChildFiles(juce::File::findFilesAndDirectories) == 1);       // one file, nothing beside it
        CHECK_FALSE(app.session.document().isModified());
        CHECK(app.session.engine().media().load(app.session.document().project().media.front()) != nullptr);
    }
    REQUIRE(there.getParentDirectory().createDirectory());
    REQUIRE(here.moveFileTo(there));

    App app(folder["settings"]);
    REQUIRE(app.session.openSong(there));
    const auto& pool = app.session.engine().media();
    CHECK(pool.isWorkingFolder());
    REQUIRE(app.session.document().project().media.size() == 1);
    const auto audio = app.session.engine().media().load(app.session.document().project().media.front());
    REQUIRE(audio != nullptr);
    CHECK(audio->frames() == 24000);
    const auto working = pool.folder();
    CHECK(working.getChildFile(juce::String::fromUTF8(sample.c_str())).existsAsFile());

    // A file that cannot be opened changes nothing.
    const auto broken = folder["broken.bitlody"];
    broken.replaceWithText("PK\3\4 broken");
    CHECK_FALSE(app.session.openSong(broken));
    CHECK(pool.folder() == working);
    CHECK(app.session.songFile() == there);

    app.session.newSong();
    CHECK_FALSE(working.exists());                      // the copy is gone, the song is not
    CHECK(there.existsAsFile());
}

TEST_CASE("songs with a Media folder still open and become one file", "[songfile]") {
    const Folder folder;
    const auto file = folder["old.bitlody"];
    App app(folder["settings"]);
    auto& pool = app.session.engine().media();
    pool.setFolder(folder["Media"], false);
    const auto media = pool.store(tone(0.25), "Old");
    REQUIRE(media);
    Project p = named("Old song");
    p.media.push_back(*media);
    p.media.back().id = p.makeId<MediaId>();
    file.replaceWithText(juce::String::fromUTF8(prettyJson(projectToJson(p)).c_str()));

    REQUIRE(app.session.openSong(file));
    CHECK(pool.load(app.session.document().project().media.front()) != nullptr);
    REQUIRE(app.session.saveSong(file));
    CHECK(SongFile::isContainer(file));
    CHECK(folder["Media"].getChildFile(juce::String::fromUTF8(media->file.c_str())).existsAsFile());     // not ours to delete

    REQUIRE(folder["Media"].deleteRecursively());
    app.session.newSong();
    REQUIRE(app.session.openSong(file));
    CHECK(app.session.document().project().name == "Old song");
    const auto audio = pool.load(app.session.document().project().media.front());
    REQUIRE(audio != nullptr);
    CHECK(audio->frames() == 12000);
}

// Needs 9 GB of file, which is empty space on most disks: test_api "[large]"
TEST_CASE("songs of more than four gigabytes", "[.large]") {
    const Folder folder;
    const auto large = folder["large.wav"], file = folder["large.bitlody"];
    {
        juce::FileOutputStream out(large);
        REQUIRE(out.setPosition((std::int64_t{1} << 32) + 1000));
        REQUIRE(out.writeText("the end", false, false, nullptr));
    }
    const auto small = wave(folder, "small.wav", 1000, 1);
    REQUIRE(SongFile::write(file, named("Large"), {{"large.wav", large}, {"small.wav", small}}));
    CHECK(nameIn(file) == "Large");
    REQUIRE(SongFile::write(file, named("Larger"), {{"large.wav", large}, {"small.wav", small}}));
    CHECK(nameIn(file) == "Larger");
    const auto archive = ArchiveReader::open(file);
    REQUIRE(archive);
    REQUIRE(archive->find("media/large.wav") != nullptr);
    CHECK(archive->find("media/large.wav")->size == static_cast<std::uint64_t>(large.getSize()));
    REQUIRE(large.deleteFile());
    const auto out = folder["out"];
    REQUIRE(out.createDirectory());
    REQUIRE(SongFile::extractMedia(file, out));
    CHECK(bytesOf(out.getChildFile("small.wav")) == bytesOf(small));
}
