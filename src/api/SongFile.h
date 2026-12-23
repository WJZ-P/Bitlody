#pragma once
// The song file "<name>.bitlody": everything of a song in one file. It is a ZIP archive, so that people, version
// control tools and scripts can look inside with what they have. docs/SONG_FORMAT.md describes it.
//
//   mimetype       "application/x-bitlody-song", first and not deflated, so that a file is recognised by its start
//   info.json      name, tempo, key, length...: enough for lists, without reading the song
//   song.json      the song itself, see core/ProjectJson.h
//   media/<name>   recordings and samples as they are
//
// Bitlody 0.1 development versions wrote song.json as the file, with a folder "Media" next to it. Those open too.
#include "core/Model.h"
#include "core/Result.h"

#include <juce_core/juce_core.h>

#include <string>
#include <utility>
#include <vector>

namespace bitlody {

inline constexpr int kSongContainerVersion = 1;

class SongFile {
public:
    using MediaFiles = std::vector<std::pair<std::string, juce::File>>;     // name in the song, where it is

    static bool isContainer(const juce::File& file);
    // song.json of a container, or the whole of an old file.
    static Result<Json> readSong(const juce::File& file);
    // info.json; empty for old files.
    static Result<Json> readInfo(const juce::File& file);
    // Puts the audio of a container into `folder`, which has to exist.
    static Result<void> extractMedia(const juce::File& file, const juce::File& folder);

    // Small songs are written completely and then take the place of the old file. When there is a lot of audio in
    // it already, only what is new is added at the end. Either way an interrupted save leaves the old song intact.
    // A recording that is missing on the disk but still in the old file is taken from there.
    static Result<void> write(const juce::File& file, const Project& song, const MediaFiles& media);

    static Json infoOf(const Project& song);
    // For lists: "128 BPM · Am · 0:38". Empty for old files and for those that cannot be read.
    static std::string summary(const juce::File& file);

    // Audio beyond this many bytes is worth the effort of adding instead of rewriting. Tests make it smaller.
    static std::int64_t rewriteBelow;
};

}  // namespace bitlody
