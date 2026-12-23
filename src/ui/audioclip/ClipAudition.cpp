#include "ui/audioclip/ClipAudition.h"

#include "api/ErrorText.h"
#include "core/TempoMap.h"
#include "ui/Overlay.h"

#include <algorithm>
#include <tuple>
#include <utility>

namespace bitlody::ui::audioclip {

namespace {

// A song with nothing but this clip in it.
ProjectPtr songWith(const Project& song, Clip clip) {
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

auto soundOf(const Clip& c) {
    const AudioContent& a = c.audio;
    return std::make_tuple(c.start, c.length, a.media, a.offsetSeconds, a.gainDb, a.fadeIn, a.fadeOut, a.stretch, a.bpm, a.semitones, a.reversed);
}

}  // namespace

bool ClipAudition::Recipe::operator==(const Recipe& o) const {
    const auto sameTempo = [](const TempoPoint& a, const TempoPoint& b) { return a.pos == b.pos && a.bpm == b.bpm && a.ramp == b.ramp; };
    return start == o.start && end == o.end && file == o.file && soundOf(clip) == soundOf(o.clip) && std::equal(tempo.begin(), tempo.end(), o.tempo.begin(), o.tempo.end(), sameTempo);
}

ClipAudition::~ClipAudition() {
    stop();
    forgetFile();
}

void ClipAudition::play(const Project& song, const Clip& clip, Tick start, Tick end) {
    stop();
    const Media* media = song.findMedia(clip.audio.media);
    if (media == nullptr || end <= start) return;
    whole_ = false;
    Recipe wanted{song.tempo, clip, media->file, start, end};
    if (file_.existsAsFile() && wanted == recipe_) {
        begin();
        return;
    }
    forgetFile();
    recipe_ = std::move(wanted);
    RenderRequest request;
    request.project = songWith(song, clip);
    request.start = start;
    request.end = end;
    request.tailSeconds = 0.0;
    request.sampleRate = std::clamp(owner_.ui.engine().sampleRate(), 44100.0, 96000.0);
    const juce::Component::SafePointer<View> alive(&owner_);
    job_ = owner_.ui.engine().render(std::move(request), [this, alive, number = ++request_](Result<RenderResult> result) {
        if (alive != nullptr && number == request_) rendered(std::move(result));
    });
    owner_.requestFrame();
}

void ClipAudition::rendered(Result<RenderResult> result) {
    job_.reset();
    owner_.requestFrame();
    if (!result) {
        if (owner_.ui.overlay != nullptr) owner_.ui.overlay->toast(errorText(result.error(), owner_.ui.chinese), Overlay::Tone::error);
        return;
    }
    // Writing takes a moment for long clips, too.
    writing_ = true;
    const auto audio = std::make_shared<AudioData>(std::move(result->mix));
    const auto file = juce::File::createTempFile(".wav");
    const auto written = std::make_shared<Result<void>>();
    const juce::Component::SafePointer<View> alive(&owner_);
    owner_.ui.inBackground([audio, file, written] { *written = writeAudioFile(*audio, file, "wav32"); },
                           [this, alive, file, written, number = request_] {
                               if (alive == nullptr || number != request_ || !written->ok()) {
                                   file.deleteFile();
                                   if (alive != nullptr && number == request_) writing_ = false;
                                   return;
                               }
                               writing_ = false;
                               file_ = file;
                               begin();
                           });
}

void ClipAudition::begin() {
    owner_.ui.engine().previewFile(file_, 0.0);
    playing_ = true;
    beganAt_ = owner_.ui.now;
    owner_.requestFrame();
}

void ClipAudition::playFile(const Project& song, MediaId id) {
    stop();
    const Media* media = song.findMedia(id);
    if (media == nullptr) return;
    whole_ = true;
    owner_.ui.engine().previewFile(owner_.ui.engine().media().fileOf(*media), 0.0);
    playing_ = true;
    beganAt_ = owner_.ui.now;
    owner_.requestFrame();
}

void ClipAudition::stop() {
    ++request_;
    if (job_) job_->cancelled = true;
    job_.reset();
    writing_ = false;
    if (std::exchange(playing_, false)) owner_.ui.engine().stopPreview();
    owner_.requestFrame();
}

void ClipAudition::tick() {
    if (playing_ && !owner_.ui.engine().isPreviewing()) playing_ = false;       // to the end, or something else is played now
    if (isActive()) owner_.requestFrame();
}

std::optional<double> ClipAudition::seconds() const { return playing_ ? std::optional<double>(std::max(0.0, owner_.ui.now - beganAt_)) : std::nullopt; }

std::optional<double> ClipAudition::songTick() const {
    if (!playing_ || whole_) return std::nullopt;
    const TempoMap tempo(recipe_.tempo, {Meter{}});
    const double tick = tempo.secondsToTicks(tempo.ticksToSeconds(static_cast<double>(recipe_.start)) + *seconds());
    return tick < static_cast<double>(recipe_.end) ? std::optional<double>(tick) : std::nullopt;
}

void ClipAudition::forgetFile() {
    if (file_ != juce::File()) file_.deleteFile();
    file_ = juce::File();
}

}  // namespace bitlody::ui::audioclip
