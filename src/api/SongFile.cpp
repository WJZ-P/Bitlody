#include "api/SongFile.h"

#include "api/Archive.h"
#include "core/ProjectJson.h"
#include "core/TempoMap.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace bitlody {

namespace {

constexpr const char* kMimeName = "mimetype";
constexpr const char* kMime = "application/x-bitlody-song";
constexpr const char* kInfo = "info.json";
constexpr const char* kSong = "song.json";
const std::string kMedia = "media/";
constexpr std::uint64_t kMostText = std::uint64_t{1} << 30;

std::string pathOf(const juce::File& f) { return f.getFullPathName().toStdString(); }
juce::String fromUtf8(const std::string& s) { return juce::String::fromUTF8(s.data(), static_cast<int>(s.size())); }

// The name of a recording inside the archive becomes a file in our folder: nothing that leads elsewhere.
bool isPlainName(const std::string& name) {
    return !name.empty() && name != "." && name != ".." && name.find_first_of("/\\:") == std::string::npos && name.find('\0') == std::string::npos;
}

Error notASong(const juce::File& file) { return makeError("bad_file", file.getFileName().toStdString() + " is not a Bitlody song."); }

Result<Json> readJson(const juce::File& file, const ArchiveReader& archive, const char* name) {
    const auto* entry = archive.find(name);
    if (entry == nullptr) return notASong(file);
    const auto text = archive.read(*entry, kMostText);
    if (!text) return text.error();
    Json j = Json::parse(*text, nullptr, false);
    if (j.is_discarded()) return makeError("bad_file", file.getFileName().toStdString() + " is damaged.");
    return j;
}

Result<ArchiveReader> openContainer(const juce::File& file) {
    auto archive = ArchiveReader::open(file);
    if (!archive) return archive;
    const auto info = readJson(file, *archive, kInfo);
    if (!info) return info.error();
    if (!info->is_object() || info->value("format", "") != std::string("bitlody-song")) return notASong(file);
    if (const auto version = info->find("container"); version != info->end() && version->is_number_integer() && version->get<int>() > kSongContainerVersion)
        return makeError("newer_file", file.getFileName().toStdString() + " was saved by a newer version of Bitlody.", "Update Bitlody to open it.");
    return archive;
}

struct Texts {
    std::string info, song;
};

Result<void> addTexts(ArchiveWriter& writer, const Texts& texts) {
    if (auto r = writer.add(kInfo, texts.info, true); !r) return r;
    return writer.add(kSong, texts.song, true);
}

// Everything anew, next to the target, which is replaced when all of it is there.
Result<void> writeAll(const juce::File& file, const Texts& texts, const SongFile::MediaFiles& media, const std::optional<ArchiveReader>& old) {
    juce::TemporaryFile temporary(file, juce::TemporaryFile::useHiddenFile);
    {
        juce::FileOutputStream out(temporary.getFile());
        if (!out.openedOk()) return makeError("write_failed", "Could not write " + pathOf(file) + ".", "Check that the folder exists and is writable.");
        ArchiveWriter writer(out);
        if (auto r = writer.add(kMimeName, kMime, false); !r) return r;
        if (auto r = addTexts(writer, texts); !r) return r;
        for (const auto& [name, source] : media) {
            if (source.existsAsFile()) {
                if (auto r = writer.addFile(kMedia + name, source); !r) return r;
            } else if (const auto* kept = old ? old->find(kMedia + name) : nullptr; kept != nullptr) {
                const auto packed = old->raw(*kept);
                if (packed == nullptr) continue;
                if (auto r = writer.addRaw(*kept, *packed); !r) return r;
            }
        }
        if (auto r = writer.finish(); !r) return r;
    }
    if (!temporary.overwriteTargetFileWithTemporary()) return makeError("write_failed", "Could not write " + pathOf(file) + ".", "Check that no other program has the file open and that the folder is writable.");
    return {};
}

// What of the file can stay where it is, or nothing when writing all of it anew is the better choice.
std::optional<std::vector<ArchiveEntry>> keepable(const juce::File& file, const ArchiveReader& old, const SongFile::MediaFiles& media) {
    if (old.wasRepaired()) return std::nullopt;
    std::vector<ArchiveEntry> kept;
    std::uint64_t audio = 0, live = 0;
    for (const auto& e : old.entries()) {
        if (e.name == kMimeName) {
            kept.push_back(e);
            live += e.bytes();
            continue;
        }
        const auto wanted = std::find_if(media.begin(), media.end(), [&](const auto& m) { return kMedia + m.first == e.name; });
        if (wanted == media.end()) continue;
        // The names of recordings contain what is in them, so the same name with the same size is the same.
        if (wanted->second.existsAsFile() && static_cast<std::uint64_t>(wanted->second.getSize()) != e.size) continue;
        kept.push_back(e);
        live += e.bytes();
        audio += e.size;
    }
    if (audio < static_cast<std::uint64_t>(std::max<std::int64_t>(0, SongFile::rewriteBelow))) return std::nullopt;
    const auto total = static_cast<std::uint64_t>(file.getSize());
    if (total > live && total - live > live / 4) return std::nullopt;       // too much in there that nobody needs
    return kept;
}

Result<void> addTo(const juce::File& file, std::vector<ArchiveEntry> kept, const Texts& texts, const SongFile::MediaFiles& media) {
    juce::FileOutputStream out(file);                                       // goes on at the end
    if (!out.openedOk()) return makeError("write_failed", "Could not write " + pathOf(file) + ".", "Check that the file is not write-protected or open in another program.");
    const auto before = out.getPosition();
    const auto known = kept;
    ArchiveWriter writer(out, std::move(kept));
    const auto all = [&]() -> Result<void> {
        for (const auto& [name, source] : media) {
            const std::string inside = kMedia + name;
            if (!source.existsAsFile() || std::any_of(known.begin(), known.end(), [&](const ArchiveEntry& e) { return e.name == inside; })) continue;
            if (auto r = writer.addFile(inside, source); !r) return r;
        }
        if (auto r = addTexts(writer, texts); !r) return r;
        return writer.finish();
    };
    auto result = all();
    if (!result && out.setPosition(before)) (void)out.truncate();           // as if nothing had happened
    return result;
}

}  // namespace

std::int64_t SongFile::rewriteBelow = std::int64_t{48} << 20;

bool SongFile::isContainer(const juce::File& file) { return ArchiveReader::looksLikeOne(file); }

Result<Json> SongFile::readSong(const juce::File& file) {
    if (!file.existsAsFile()) return makeError("not_found", "There is no file " + pathOf(file));
    if (isContainer(file)) {
        const auto archive = openContainer(file);
        if (!archive) return archive.error();
        return readJson(file, *archive, kSong);
    }
    Json j = Json::parse(file.loadFileAsString().toStdString(), nullptr, false);
    if (j.is_discarded()) return notASong(file);
    return j;
}

Result<Json> SongFile::readInfo(const juce::File& file) {
    if (!isContainer(file)) return Json(Json::object());
    const auto archive = openContainer(file);
    if (!archive) return archive.error();
    return readJson(file, *archive, kInfo);
}

Result<void> SongFile::extractMedia(const juce::File& file, const juce::File& folder) {
    const auto archive = openContainer(file);
    if (!archive) return archive.error();
    std::int64_t needed = 0;
    for (const auto& e : archive->entries())
        if (e.name.compare(0, kMedia.size(), kMedia) == 0) needed += static_cast<std::int64_t>(e.size);
    if (const auto space = folder.getBytesFreeOnVolume(); space > 0 && needed > space)
        return makeError("write_failed", "There is not enough space on the disk to open this song.", "It needs " + std::to_string(needed / 1000000) + " MB while it is open.");
    for (const auto& e : archive->entries()) {
        if (e.name.compare(0, kMedia.size(), kMedia) != 0) continue;
        const auto name = e.name.substr(kMedia.size());
        if (!isPlainName(name)) continue;
        // One damaged recording must not cost the whole song: it is shown as missing.
        const auto target = folder.getChildFile(fromUtf8(name));
        if (auto r = archive->extract(e, target); !r) {
            target.deleteFile();
            if (r.error().code == "write_failed") return r;
        }
    }
    return {};
}

Json SongFile::infoOf(const Project& song) {
    const TempoMap map(song);
    const auto end = song.contentEnd();
    Json info = {{"format", "bitlody-song"}, {"container", kSongContainerVersion}, {"app", BITLODY_VERSION}, {"saved", juce::Time::getCurrentTime().toISO8601(true).toStdString()},
                 {"name", song.name}, {"tracks", song.tracks.size()}, {"seconds", std::round(map.ticksToSeconds(static_cast<double>(end)) * 100.0) / 100.0}, {"bars", end > 0 ? map.barIndexAt(end - 1) + 1 : 0}};
    if (!song.author.empty()) info["author"] = song.author;
    const Json full = projectToJson(song);
    if (const auto key = full.find("key"); key != full.end()) info["key"] = *key;
    if (const auto tempo = full.find("tempo"); tempo != full.end() && tempo->is_array() && !tempo->empty()) info["bpm"] = tempo->front().value("bpm", 120.0);
    return info;
}

std::string SongFile::summary(const juce::File& file) {
    const auto info = readInfo(file);
    if (!info || !info->is_object()) return {};
    std::string text;
    const auto add = [&](const std::string& part) { text += (text.empty() ? "" : " \xc2\xb7 ") + part; };
    if (const auto bpm = info->find("bpm"); bpm != info->end() && bpm->is_number()) add(juce::String(bpm->get<double>(), 2).trimCharactersAtEnd("0").trimCharactersAtEnd(".").toStdString() + " BPM");
    if (const auto key = info->find("key"); key != info->end() && key->is_object()) {
        const auto root = key->find("root"), scale = key->find("scale");
        if (root != key->end() && root->is_string()) add(root->get<std::string>() + (scale != key->end() && scale->is_string() && scale->get<std::string>().find("minor") != std::string::npos ? "m" : ""));
    }
    if (const auto seconds = info->find("seconds"); seconds != info->end() && seconds->is_number() && seconds->get<double>() >= 1.0) {
        const auto whole = std::lround(std::min(seconds->get<double>(), 360000.0));
        add(std::to_string(whole / 60) + ":" + (whole % 60 < 10 ? "0" : "") + std::to_string(whole % 60));
    }
    return text;
}

Result<void> SongFile::write(const juce::File& file, const Project& song, const MediaFiles& media) {
    MediaFiles inside;
    for (const auto& m : media)
        if (isPlainName(m.first) && std::none_of(inside.begin(), inside.end(), [&](const auto& other) { return other.first == m.first; })) inside.push_back(m);
    const Texts texts{prettyJson(infoOf(song)), prettyJson(projectToJson(song))};
    std::optional<ArchiveReader> old;
    if (isContainer(file))
        if (auto archive = openContainer(file)) old = std::move(*archive);
    if (old)
        if (auto kept = keepable(file, *old, inside)) return addTo(file, std::move(*kept), texts, inside);
    return writeAll(file, texts, inside, old);
}

}  // namespace bitlody
