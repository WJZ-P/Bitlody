#include "ui/audioclip/AudioModel.h"

#include "dsp/Analysis.h"
#include "engine/Engine.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace bitlody::ui::audioclip {

namespace {

constexpr double kMeasureAfter = 0.25;          // seconds without a change before the loudness is measured again
constexpr double kLookAgain = 1.5;              // seconds between two looks at a file that was not there
constexpr double kSame = 0.002;                 // cuts closer than this are one

bool isSame(double a, double b) noexcept { return std::abs(a - b) < kSame; }
void drop(std::vector<double>& from, double value) { std::erase_if(from, [value](double v) { return isSame(v, value); }); }

}  // namespace

AudioModel::AudioModel(UiContext& context, View& owner) : ui(context), audition(owner), owner_(owner), song_(context.doc().snapshot()), tempo_(std::make_shared<TempoMap>(*song_)) {
    peaksReady_ = ui.engine().media().peaksReady.connect([this] {
        lookForPeaks();
        ui.requestFrame();
    });
    editorChanged_ = ui.editor().changed.connect([this] { ui.requestFrame(); });
}

AudioModel::~AudioModel() = default;

// ------------------------------------------------------------------------------------- what is shown
// The clip that the user works on. As long as none was opened: what the selected track plays at the playhead.
void AudioModel::choose() {
    const Project& p = ui.project();
    const auto& e = ui.editor();
    const Track* owner = nullptr;
    if (const Clip* c = p.findClip(e.clip, &owner)) {
        wanted_ = c->id;
        automatic_ = false;
        return;
    }
    const Track* t = p.findTrack(e.track);
    if (automatic_ && p.findClip(wanted_, &owner) && owner == t) return;        // stays with its first choice
    wanted_ = {};
    automatic_ = false;
    if (!t || t->type != TrackType::audio) return;
    const double now = ui.engine().transport().tick;
    for (const auto& c : t->clips) {
        if (wanted_ && static_cast<double>(c->start) > now) break;
        wanted_ = c->id;
        automatic_ = true;
    }
}

void AudioModel::refresh() {
    if (read()) ++changes_;
}

// True when something is different from before.
bool AudioModel::read() {
    const auto& e = ui.editor();
    const bool other = revision_ != ui.doc().revision();
    if (!other && e.clip == editorClip_ && e.track == editorTrack_ && revision_ != 0) return false;
    choose();
    editorClip_ = e.clip;
    editorTrack_ = e.track;
    if (other) {
        song_ = ui.doc().snapshot();
        tempo_ = std::make_shared<TempoMap>(*song_);
        revision_ = ui.doc().revision();
    }
    const bool otherClip = wanted_ != shown_;
    if (otherClip && shown_) views_[shown_] = {axis.targetStart(), axis.targetEnd()};
    shown_ = wanted_;
    track_ = nullptr;
    clip_ = song_->findClip(shown_, &track_);
    if (clip_ && clip_->type == ClipType::audio) {
        content_ = Content::clip;
        const bool turned = !otherClip && clip_->audio.reversed != wasReversed_;
        wasReversed_ = clip_->audio.reversed;
        readClip(otherClip, turned);
        return true;
    }
    content_ = clip_ ? Content::midi : Content::nothing;
    clip_ = nullptr;
    media_ = nullptr;
    selection = {};
    if (!track_) {
        track_ = song_->findTrack(e.track);
        if (track_ && track_->type == TrackType::audio) content_ = Content::emptyTrack;
    }
    audition.stop();
    return true;
}

void AudioModel::readClip(bool otherClip, bool turned) {
    media_ = song_->findMedia(clip_->audio.media);
    const double seconds = media_ ? media_->seconds() : 0.0, rate = media_ ? media_->sampleRate : 48000.0;
    const bool whole = axis.isWhole(), sameFile = media_ && loaded_ == media_->id && loadedFile_ == media_->file;
    const double from = axis.targetStart(), to = axis.targetEnd();
    time_ = ClipTime(tempo_, *clip_, std::max(seconds, 1.0e-3));
    for (auto* wave : {&picture, &overview}) wave->setLoop(time_.origin(), time_.passSeconds(), time_.end());
    axis.setRange(std::min(0.0, time_.begin()), std::max({seconds, time_.end(), 1.0e-3}), rate);
    if (otherClip) {
        audition.stop();
        selection = {};
        added_.clear();
        removed_.clear();
        const auto before = views_.find(shown_);
        if (before != views_.end()) axis.show(before->second.start, before->second.end, false);
        else axis.showAll(false);
    } else if (turned) {
        axis.show(seconds - to, seconds - from, false);         // the same part of the file stays in view
    } else if (whole) {
        axis.showAll(sameFile);
    }
    selection.start = std::clamp(selection.start, clip_->start, clip_->end());
    selection.end = std::clamp(selection.end, selection.start, clip_->end());
    readFile();
    findCuts();
}

void AudioModel::openClip(ClipId id) {
    auto& e = ui.editor();
    const Track* owner = nullptr;
    if (!ui.project().findClip(id, &owner)) return;
    e.clip = id;
    e.track = owner->id;
    e.tracks.clear();
    e.notes.clear();
    e.clips = {id};
    e.notify();
}

// -------------------------------------------------------------------------------------- the recording
juce::File AudioModel::file() const { return media_ ? ui.engine().media().fileOf(*media_) : juce::File(); }

void AudioModel::readFile() {
    const MediaId id = media_ ? media_->id : MediaId{};
    const std::string name = media_ ? media_->file : std::string();
    if (id == loaded_ && name == loadedFile_) {
        picture.setSource(peaks_, audio_, clip_->audio.reversed);
        overview.setSource(peaks_, audio_, clip_->audio.reversed);
        return;
    }
    loaded_ = id;
    loadedFile_ = name;
    ++request_;
    peaks_.reset();
    audio_.reset();
    findings_.reset();
    measured_ = asked_ = {};
    loadingSince_ = ui.now;
    recording_ = media_ ? Recording::loading : Recording::missing;
    lookForPeaks();
    if (!media_) return;
    if (const auto it = known_.find(name); it != known_.end()) findings_ = it->second;
    const juce::Component::SafePointer<View> alive(&owner_);
    ui.engine().media().loadAsync(*media_, [this, alive, number = request_](AudioDataPtr audio) {
        if (alive == nullptr || number != request_) return;
        audio_ = std::move(audio);
        recording_ = audio_ ? Recording::ready : Recording::missing;
        if (clip_) {
            picture.setSource(peaks_, audio_, clip_->audio.reversed);
            overview.setSource(peaks_, audio_, clip_->audio.reversed);
        }
        if (audio_ && !findings_) analyse();
        ui.requestFrame();
    });
}

void AudioModel::lookForPeaks() {
    if (media_ && !peaks_) peaks_ = ui.engine().media().peaks(*media_);
    const bool reversed = clip_ && clip_->audio.reversed;
    picture.setSource(peaks_, audio_, reversed);
    overview.setSource(peaks_, audio_, reversed);
}

void AudioModel::analyse() {
    const auto found = std::make_shared<Findings>();
    const juce::Component::SafePointer<View> alive(&owner_);
    ui.inBackground(
        [audio = audio_, found] {
            dsp::AnalysisOptions options;
            options.loudnessInterval = 0.0;
            options.harmony = false;
            const auto report = dsp::analyse(*audio, options);
            found->transients = weighTransients(*audio, report.onsets);
            if (report.bpmConfidence > 0.2) found->bpm = report.bpm;
        },
        [this, alive, found, name = loadedFile_] {
            if (alive == nullptr) return;
            if (known_.size() > 32) known_.clear();
            known_[name] = found;
            if (name != loadedFile_) return;
            findings_ = found;
            findCuts();
            ui.requestFrame();
        });
}

// ----------------------------------------------------------------------------------------- loudness
AudioModel::Part AudioModel::wantedLevel() const {
    Part p;
    if (!clip_ || !media_) return p;
    p.media = media_->id;
    const double start = static_cast<double>(clip_->start), end = static_cast<double>(clip_->end());
    const double a = std::clamp(time_.filePlace(time_.begin()), 0.0, time_.seconds()), b = std::clamp(time_.filePlace(time_.end()), 0.0, time_.seconds());
    const double in = time_.placeAt(start + static_cast<double>(clip_->audio.fadeIn)) - time_.begin(), out = time_.end() - time_.placeAt(end - static_cast<double>(clip_->audio.fadeOut));
    p.from = std::min(a, b);
    p.to = std::max(a, b);
    p.fadeAtFrom = clip_->audio.reversed ? out : in;
    p.fadeAtTo = clip_->audio.reversed ? in : out;
    return p;
}

void AudioModel::measure() {
    if (!audio_ || measuring_) return;
    const Part wanted = wantedLevel();
    if (wanted == measured_) return;
    ui.requestFrame();
    if (!(wanted == asked_)) {
        asked_ = wanted;
        askedAt_ = ui.now;
    }
    if (gesture.isOpen() || (measured_.media == wanted.media && ui.now - askedAt_ < kMeasureAfter)) return;

    measuring_ = true;
    const auto level = std::make_shared<Level>();
    const juce::Component::SafePointer<View> alive(&owner_);
    ui.inBackground(
        [audio = audio_, wanted, level] {
            const double rate = audio->sampleRate;
            const auto first = std::clamp<std::int64_t>(std::llround(wanted.from * rate), 0, audio->frames()), last = std::clamp<std::int64_t>(std::llround(wanted.to * rate), first, audio->frames());
            if (last <= first) return;
            AudioData part;
            part.sampleRate = rate;
            for (int c = 0; c < audio->numChannels(); ++c) part.channels.emplace_back(audio->channel(c) + first, audio->channel(c) + last);
            const auto size = static_cast<std::size_t>(last - first);
            const auto in = std::min(size, static_cast<std::size_t>(std::max(0.0, wanted.fadeAtFrom * rate))), out = std::min(size, static_cast<std::size_t>(std::max(0.0, wanted.fadeAtTo * rate)));
            for (auto& x : part.channels) {
                for (std::size_t i = 0; i < in; ++i) x[i] *= fadeGain(static_cast<double>(i) / static_cast<double>(in));
                for (std::size_t i = 0; i < out; ++i) x[size - 1 - i] *= fadeGain(static_cast<double>(i) / static_cast<double>(out));
            }
            dsp::AnalysisOptions options;
            options.loudnessInterval = 0.0;
            options.rhythm = options.harmony = false;
            const auto report = dsp::analyse(part, options);
            *level = {report.integratedLufs, report.truePeakDb, report.samplePeakDb};
        },
        [this, alive, wanted, level, number = request_] {
            if (alive == nullptr) return;
            measuring_ = false;
            ui.requestFrame();
            if (number != request_) return;                     // it was about another file
            measured_ = wanted;
            level_ = *level;
            ui.requestFrame();
        });
}

std::optional<AudioModel::Level> AudioModel::level() const {
    if (!clip_ || !media_ || measured_.media != media_->id) return std::nullopt;
    const auto louder = [gain = clip_->audio.gainDb](double db) { return db <= kSilenceDb || gain <= kSilenceDb ? kSilenceDb : std::max(kSilenceDb, db + gain); };
    return Level{louder(level_.lufs), louder(level_.truePeakDb), louder(level_.samplePeakDb)};
}

// -------------------------------------------------------------------------------------------- slices
void AudioModel::setCutBy(CutBy by) {
    cutBy_ = by;
    removed_.clear();
    findCuts();
    ui.requestFrame();
}

void AudioModel::setSensitivity(double value) {
    sensitivity_ = std::clamp(value, 0.0, 1.0);
    findCuts();
    ui.requestFrame();
}

void AudioModel::findCuts() {
    cuts_.clear();
    if (!clip_ || !media_) return;
    const double a = std::clamp(time_.filePlace(time_.begin()), 0.0, time_.seconds()), b = std::clamp(time_.filePlace(time_.end()), 0.0, time_.seconds());
    const double from = std::min(a, b), to = std::max(a, b);
    if (cutBy_ == CutBy::transients) {
        if (findings_) cuts_ = chooseCuts(findings_->transients, sensitivity_, from, to);
    } else {
        // Along the lines of the song, so that every slice begins in time.
        const Tick bar = tempo_->barStart(tempo_->barIndexAt(clip_->start));
        const Tick beat = kTicksPerBeat * 4 / std::max(1, tempo_->meterAt(clip_->start).den);
        Tick step = cutBy_ == CutBy::sixteenth ? kTicks16th : cutBy_ == CutBy::eighth ? kTicksPerBeat / 2 : beat;
        for (Tick at = bar; at < clip_->end();) {
            if (at > clip_->start) cuts_.push_back(time_.filePlace(time_.placeAt(static_cast<double>(at))));
            at += cutBy_ == CutBy::bar ? std::max<Tick>(1, tempo_->barLengthAt(at)) : step;
        }
        std::erase_if(cuts_, [&](double c) { return c < from + kShortestSlice || c > to - kShortestSlice; });
    }
    for (const double c : removed_) drop(cuts_, c);
    for (const double c : added_)
        if (c > from && c < to && std::none_of(cuts_.begin(), cuts_.end(), [c](double o) { return isSame(o, c); })) cuts_.push_back(c);
    std::sort(cuts_.begin(), cuts_.end());
}

void AudioModel::toggleCut(double place, double reach) {
    const double at = time_.filePlace(place);
    const auto nearest = std::min_element(cuts_.begin(), cuts_.end(), [at](double a, double b) { return std::abs(a - at) < std::abs(b - at); });
    if (nearest != cuts_.end() && std::abs(*nearest - at) <= reach) {
        const double gone = *nearest;
        drop(added_, gone);
        removed_.push_back(gone);
    } else {
        drop(removed_, at);
        added_.push_back(at);
    }
    findCuts();
    ui.requestFrame();
}

int AudioModel::moveCut(int index, double place) {
    if (index < 0 || index >= static_cast<int>(cuts_.size())) return -1;
    const double from = cuts_[static_cast<std::size_t>(index)], to = time_.filePlace(place);
    if (std::none_of(added_.begin(), added_.end(), [from](double a) { return isSame(a, from); })) removed_.push_back(from);
    drop(added_, from);
    drop(removed_, to);
    added_.push_back(to);
    findCuts();
    ui.requestFrame();
    const auto it = std::min_element(cuts_.begin(), cuts_.end(), [to](double a, double b) { return std::abs(a - to) < std::abs(b - to); });
    return it == cuts_.end() ? -1 : static_cast<int>(it - cuts_.begin());
}

std::vector<Tick> AudioModel::cutTicks() const {
    std::vector<Tick> out;
    for (const double c : cuts_) out.push_back(static_cast<Tick>(std::llround(time_.tickAt(time_.filePlace(c)))));
    std::sort(out.begin(), out.end());
    return out;
}

// ------------------------------------------------------------------------------------------- changes
bool AudioModel::edit(const std::string& label, const std::function<Result<void>(Project&, ClipId)>& fn) {
    if (!clip_) return false;
    const ClipId id = clip_->id;
    if (auto& e = ui.editor(); e.clip != id) {                  // it was only suggested so far
        e.clip = id;
        e.notes.clear();
        e.notify();
    }
    const bool done = gesture.edit(label, [&](Project& p) { return fn(p, id); }).ok();
    refresh();                                                  // the next movement of the mouse counts on it
    ui.requestFrame();
    return done;
}

bool AudioModel::editNow(const std::string& label, const std::function<Result<void>(Project&, ClipId)>& fn) {
    const bool done = edit(label, fn);
    gesture.end();
    return done;
}

bool AudioModel::change(const std::string& label, const edit::ClipChanges& changes) {
    return edit(label, [&](Project& p, ClipId id) { return edit::setClips(p, {id}, changes); });
}

bool AudioModel::changeNow(const std::string& label, const edit::ClipChanges& changes) {
    const bool done = change(label, changes);
    gesture.end();
    return done;
}

// ----------------------------------------------------------------------------------- frames and sound
void AudioModel::setZoomY(float zoom) noexcept {
    zoomY_.set(std::clamp(zoom, 1.0f, 24.0f));
    ui.requestFrame();
}

void AudioModel::tick(double dt) {
    audition.tick();
    if (ui.reducedMotion) {
        axis.finish();
        zoomY_.snap(zoomY_.target());
    }
    if (axis.step(dt)) ui.requestFrame();
    if (zoomY_.step(dt)) ui.requestFrame();
    if (!clip_) return;
    if ((!peaks_ || recording_ == Recording::missing) && ui.now - lookedAt_ > kLookAgain) {
        lookedAt_ = ui.now;
        if (recording_ == Recording::missing && media_ && file().existsAsFile()) {
            loaded_ = {};                                       // it has come back
            readFile();
        }
        lookForPeaks();
    }
    measure();
}

void AudioModel::toggleAudition() {
    if (audition.isActive()) {
        audition.stop();
        return;
    }
    if (!clip_) return;
    const Range part = selection.empty() ? Range{clip_->start, clip_->end()} : selection;
    audition.play(*song_, *clip_, part.start, part.end);
}

std::optional<double> AudioModel::playhead() const {
    if (const auto tick = audition.songTick()) return tick;
    return ui.engine().transport().tick;
}

}  // namespace bitlody::ui::audioclip
