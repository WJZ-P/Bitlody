#include "ui/audioclip/Slicing.h"

#include "core/Edit.h"
#include "core/TempoMap.h"
#include "devices/Device.h"
#include "ui/audioclip/ClipTime.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <utility>

namespace bitlody::ui::audioclip {

namespace {

constexpr double kLook = 0.03;                  // seconds before and after an onset that are compared
constexpr double kRange = 36.0;                 // dB between the hardest attack and strength 0

double levelOf(const AudioData& audio, double from, double to) noexcept {
    const auto first = std::clamp<std::int64_t>(static_cast<std::int64_t>(from * audio.sampleRate), 0, audio.frames());
    const auto last = std::clamp<std::int64_t>(static_cast<std::int64_t>(to * audio.sampleRate), first, audio.frames());
    if (last == first) return 0.0;
    double sum = 0.0;
    for (int c = 0; c < audio.numChannels(); ++c) {
        const float* x = audio.channel(c);
        for (std::int64_t i = first; i < last; ++i) sum += static_cast<double>(x[i]) * x[i];
    }
    return std::sqrt(sum / static_cast<double>((last - first) * audio.numChannels()));
}

}  // namespace

std::vector<Transient> weighTransients(const AudioData& audio, const std::vector<double>& onsets) {
    std::vector<Transient> out;
    std::vector<double> rises;
    double hardest = 1.0e-6;
    for (const double at : onsets) {
        const double rise = std::max(1.0e-7, levelOf(audio, at, at + kLook) - levelOf(audio, at - kLook, at));
        rises.push_back(rise);
        hardest = std::max(hardest, rise);
    }
    for (std::size_t i = 0; i < onsets.size(); ++i)
        out.push_back({onsets[i], static_cast<float>(std::clamp(1.0 + 20.0 * std::log10(rises[i] / hardest) / kRange, 0.0, 1.0))});
    std::sort(out.begin(), out.end(), [](const Transient& a, const Transient& b) { return a.at < b.at; });
    return out;
}

std::vector<double> chooseCuts(const std::vector<Transient>& transients, double sensitivity, double from, double to) {
    std::vector<double> cuts;
    double last = from;
    for (const auto& t : transients) {
        if (static_cast<double>(t.strength) < 1.0 - sensitivity - 1.0e-9 || t.at < last + kShortestSlice || t.at > to - kShortestSlice) continue;
        cuts.push_back(t.at);
        last = t.at;
    }
    return cuts;
}

Result<std::vector<ClipId>> cutClip(Project& project, ClipId id, std::vector<Tick> at) {
    const auto clip = edit::requireClip(project, id);
    if (!clip) return clip.error();
    const Tick start = (*clip)->start, end = (*clip)->end();
    std::sort(at.begin(), at.end());
    std::vector<ClipId> pieces{id};
    Tick last = start;
    for (const Tick t : at) {
        if (t <= last || t >= end) continue;
        const auto right = edit::splitClip(project, pieces.back(), t);
        if (!right) return right.error();
        pieces.push_back(*right);
        last = t;
    }
    return pieces;
}

Result<ClipId> cutOut(Project& project, ClipId id, Tick start, Tick end) {
    const auto clip = edit::requireClip(project, id);
    if (!clip) return clip.error();
    const Tick from = std::max(start, (*clip)->start), to = std::min(end, (*clip)->end());
    if (to <= from) return makeError("out_of_range", "The selected part lies outside of the clip.");
    ClipId piece = id;
    if (from > (*clip)->start) {
        const auto right = edit::splitClip(project, id, from);
        if (!right) return right.error();
        piece = *right;
    }
    if (const Clip* rest = project.findClip(piece); to < rest->end())
        if (const auto right = edit::splitClip(project, piece, to); !right) return right.error();
    return piece;
}

Result<Sliced> sliceToSampler(Project& project, ClipId id, std::vector<double> cuts, const std::string& name) {
    const Track* owner = nullptr;
    const auto found = edit::requireClip(project, id, &owner);
    if (!found) return found.error();
    const Clip clip = **found;
    const Media* media = project.findMedia(clip.audio.media);
    const DeviceSpec* spec = findDeviceSpec("sampler");
    if (clip.type != ClipType::audio || !media || !spec || media->seconds() <= 0.0) return makeError("wrong_type", "Only audio clips can be sliced.");

    // The pieces in the order of the file. A clip that plays backwards begins with the last of them.
    const double total = media->seconds();
    const ClipTime time(std::make_shared<TempoMap>(project), clip, total);
    const double a = std::clamp(time.filePlace(time.begin()), 0.0, total), b = std::clamp(time.filePlace(time.end()), 0.0, total);
    const double from = std::min(a, b), to = std::max(a, b);
    if (to - from < 1.0e-3) return makeError("out_of_range", "The clip plays nothing of its file.");
    std::sort(cuts.begin(), cuts.end());
    std::vector<double> edges{from};
    for (const double cut : cuts)
        if (cut > edges.back() + 1.0e-3 && cut < to - 1.0e-3 && edges.size() < static_cast<std::size_t>(kMostSlices)) edges.push_back(cut);
    edges.push_back(to);
    const int pieces = static_cast<int>(edges.size()) - 1;

    const DevicePreset* preset = nullptr;
    for (const auto& p : spec->presets)
        if (p.name == "Loop Slicer") preset = &p;
    Device sampler = makeDevice(*spec, preset);
    sampler.name = media->name;
    sampler.params["gain"] = std::clamp(clip.audio.gainDb, -36.0, 24.0);
    const double whole = std::round(clip.audio.semitones);
    sampler.params["tune"] = whole;
    sampler.params["fine"] = std::clamp((clip.audio.semitones - whole) * 100.0, -100.0, 100.0);
    Json slices = Json::array();
    for (int i = 0; i < pieces; ++i) slices.push_back(edges[static_cast<std::size_t>(i)] / total);
    Json state = sampler.state->is_object() ? *sampler.state : Json::object();
    state["sample"] = media->id.str();
    state["start"] = from / total;
    state["end"] = to / total;
    state["reverse"] = clip.audio.reversed;
    state["slices"] = std::move(slices);
    sampler.state = Cow<Json>(std::move(state));

    edit::NewTrack options;
    options.name = name;
    options.index = project.trackIndex(owner->id) + 1;
    options.parent = owner->parent;
    options.color = owner->color;
    const double volume = owner->volumeDb, pan = owner->pan;
    const auto track = edit::addTrack(project, options);
    if (!track) return track.error();
    Track& made = *project.editTrack(*track);
    made.volumeDb = volume;
    made.pan = pan;
    if (const auto device = edit::addDevice(project, *track, std::move(sampler), [](const Device&) { return edit::DeviceRole::instrument; }); !device) return device.error();

    Clip notes;
    notes.start = clip.start;
    notes.length = clip.length;
    notes.name = clip.name;
    MidiContent& content = notes.midi.edit();
    for (int i = 0; i < pieces; ++i) {
        const double first = edges[static_cast<std::size_t>(i)], last = edges[static_cast<std::size_t>(i) + 1];
        const double place = time.filePlace(clip.audio.reversed ? last : first);
        Note n;
        n.pitch = static_cast<std::uint8_t>(kFirstSliceKey + i);
        n.velocity = 127;                       // as loud as in the file
        n.start = std::max<Tick>(0, static_cast<Tick>(std::llround(time.tickAt(place))) - clip.start);
        n.length = std::max<Tick>(edit::kShortest, static_cast<Tick>(std::llround(time.tickAt(place + last - first))) - clip.start - n.start);
        content.notes.push_back(n);
    }
    std::sort(content.notes.begin(), content.notes.end(), noteOrder);
    const auto placed = edit::placeClip(project, *track, std::move(notes));
    if (!placed) return placed.error();
    edit::ClipChanges mute;
    mute.muted = true;
    if (const auto r = edit::setClips(project, {id}, mute); !r) return r.error();
    return Sliced{*track, *placed, pieces};
}

}  // namespace bitlody::ui::audioclip
