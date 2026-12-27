#include "engine/DryClip.h"

#include <memory>
#include <utility>

namespace bitlody {

bool sameDryClip(const Clip& a, const Clip& b) noexcept {
    return a.type == b.type && a.start == b.start && a.length == b.length && a.offset == b.offset &&
           a.loop == b.loop && a.loopLength == b.loopLength && a.audio == b.audio;
}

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
