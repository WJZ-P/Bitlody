#include "engine/Freeze.h"

#include "core/TempoMap.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

namespace bitlody::engine {

ProjectPtr playbackProject(ProjectPtr source) {
    if (std::none_of(source->tracks.begin(), source->tracks.end(), [](const auto& t) { return t->frozenMedia; })) return source;
    auto playback = std::make_shared<Project>(*source);
    const TempoMap map(*source);
    for (auto& ref : playback->tracks) {
        if (!ref->frozenMedia) continue;
        const Media* media = source->findMedia(ref->frozenMedia);
        if (!media) continue;
        Track& t = ref.edit();
        Clip c;
        c.id = playback->makeId<ClipId>();
        c.type = ClipType::audio;
        c.audio.media = media->id;
        c.length = std::max<Tick>(1, static_cast<Tick>(std::ceil(map.secondsToTicks(media->seconds()))));
        t.type = TrackType::audio;
        t.armed = false;
        t.monitor = MonitorMode::off;
        t.devices.clear();
        t.clips.clear();
        t.clips.emplace_back(std::move(c));
        std::erase_if(t.automation, [](const auto& lane) { return static_cast<bool>(lane->target.device); });
        t.frozenMedia = {};
    }
    return playback;
}

ProjectPtr isolatedInstrument(const Project& project, const Track& track) {
    auto isolated = std::make_shared<Project>(project);
    isolated->tracks.clear();
    isolated->tracks.emplace_back(track);
    Track& source = isolated->tracks.front().edit();
    source.sends.clear();
    source.parent = {};
    source.volumeDb = source.pan = 0.0;
    source.solo = source.mute = false;
    std::erase_if(source.automation, [](const auto& lane) { return !lane->target.device; });
    isolated->master = Project::createEmpty().master;
    isolated->master.edit().id = project.master->id;
    return isolated;
}

}  // namespace bitlody::engine
