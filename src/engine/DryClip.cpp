#include "engine/DryClip.h"

#include <memory>
#include <utility>

namespace bitlody {

// A song with nothing but this clip in it.
ProjectPtr dryClipSong(const Project& song, Clip clip) {
    auto alone = std::make_shared<Project>(Project::createEmpty());
    alone->tempo = song.tempo;
    alone->meters = song.meters;
    alone->nextId = song.nextId;                            // the ids of the clip and its file are taken
    if (const Media* media = song.findMedia(clip.audio.media)) alone->media.push_back(*media);
    clip.muted = false;
    Track track;
    track.id = alone->makeId<TrackId>();
    track.type = TrackType::audio;
    track.clips.emplace_back(std::move(clip));
    alone->tracks.emplace_back(std::move(track));
    return alone;
}

}  // namespace bitlody
