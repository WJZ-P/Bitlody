#include "ui/ai/Compare.h"

#include "api/ErrorText.h"
#include "engine/MediaPool.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace bitlody::ui::ai {

namespace {

double clock() { return juce::Time::getMillisecondCounterHiRes() / 1000.0; }

AudioData from(const AudioData& audio, double seconds) {
    const auto first = static_cast<std::ptrdiff_t>(std::clamp<std::int64_t>(static_cast<std::int64_t>(seconds * audio.sampleRate), 0, audio.frames()));
    AudioData part;
    part.sampleRate = audio.sampleRate;
    for (const auto& channel : audio.channels) part.channels.emplace_back(channel.begin() + first, channel.end());
    return part;
}

}  // namespace

Compare::~Compare() {
    alive_.reset();
    for (auto& t : takes_)
        if (t.job) t.job->cancelled = true;
    if (sounds_) ui_.engine().stopPreview();
    playing_.deleteFile();
}

void Compare::set(ProjectPtr before, ProjectPtr after, TickRange range) {
    if (before == takes_[0].song && after == takes_[1].song && range.start == range_.start && range.end == range_.end) return;
    stop();
    // A take that is still right is kept: usually only the proposal goes on.
    const bool sameRange = range.start == range_.start && range.end == range_.end;
    std::array<ProjectPtr, 2> songs{std::move(before), std::move(after)};
    for (std::size_t i = 0; i < takes_.size(); ++i) {
        if (sameRange && takes_[i].song == songs[i]) continue;
        if (takes_[i].job) takes_[i].job->cancelled = true;
        takes_[i] = Take{std::move(songs[i]), nullptr, nullptr};
    }
    range_ = range;
    problem_.clear();
    changed();
}

float Compare::progress() const noexcept {
    const auto& job = take(version_).job;
    return job ? job->progress.load() : 0.0f;
}

double Compare::heard() const noexcept { return sounds_ ? offset_ + (clock() - startedAt_) : offset_; }

float Compare::position() const noexcept {
    const auto& audio = take(version_).audio;
    return audio && audio->seconds() > 0.0 ? static_cast<float>(std::clamp(heard() / audio->seconds(), 0.0, 1.0)) : 0.0f;
}

void Compare::play(Version version) {
    if (range_.end <= range_.start || take(version).song == nullptr) return;
    const double at = on_ ? heard() : 0.0;
    ui_.engine().stop();                            // or the song sounds as well
    version_ = version;
    on_ = true;
    problem_.clear();
    if (take(version).audio) startAt(at);
    else {
        offset_ = at;
        if (std::exchange(sounds_, false)) ui_.engine().stopPreview();
        render(version);
    }
    startTimerHz(30);
    changed();
}

void Compare::stop() {
    if (!on_) return;
    on_ = false;
    offset_ = 0.0;
    ++file_;
    stopTimer();
    if (std::exchange(sounds_, false)) ui_.engine().stopPreview();
    changed();
}

void Compare::render(Version version) {
    Take& t = take(version);
    if (t.job || t.song == nullptr) return;
    RenderRequest r;
    r.project = t.song;
    r.start = range_.start;
    r.end = range_.end;
    r.tailSeconds = 0.0;                            // it is played in a loop
    t.job = ui_.engine().render(std::move(r), [this, alive = std::weak_ptr<bool>(alive_), version, song = t.song](Result<RenderResult> result) {
        if (alive.expired() || take(version).song != song) return;
        take(version).job.reset();
        if (!result) {
            if (result.error().code == "cancelled") return;
            problem_ = errorText(result.error(), ui_.chinese);
            if (version == version_) stop();
            changed();
            return;
        }
        take(version).audio = std::make_shared<const AudioData>(std::move(result->mix));
        if (on_ && version == version_ && !sounds_) startAt(offset_);
        // The other one is wanted next, almost certainly.
        const Version other = version == Version::before ? Version::after : Version::before;
        if (on_ && take(other).audio == nullptr) render(other);
        changed();
    });
}

void Compare::startAt(double seconds) {
    const AudioDataPtr audio = take(version_).audio;
    if (audio->frames() == 0) {
        problem_ = ui_.tr("There is nothing to hear here.", "这里没有声音。");
        stop();
        changed();
        return;
    }
    if (seconds >= audio->seconds() - 0.05) seconds = 0.0;
    const int number = ++file_;
    const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("Bitlody previews");
    const auto file = folder.getChildFile("compare-" + juce::Uuid().toString().substring(0, 12) + ".wav");
    const auto good = std::make_shared<bool>(false);
    // The old version goes on until the new one is there, so nothing is heard of the change but the difference.
    ui_.inBackground([audio, seconds, file, folder, good] {
        folder.createDirectory();
        *good = writeAudioFile(from(*audio, seconds), file, "wav32").ok();
    }, [this, alive = std::weak_ptr<bool>(alive_), file, good, number, seconds] {
        if (alive.expired() || number != file_ || !on_) {
            file.deleteFile();
            return;
        }
        playing_.deleteFile();
        playing_ = file;
        if (!*good) {
            problem_ = ui_.tr("The preview could not be written.", "无法写入试听文件。");
            stop();
            changed();
            return;
        }
        ui_.engine().previewFile(file, 0.0);
        sounds_ = true;
        offset_ = seconds;
        startedAt_ = clock();
        changed();
    });
}

void Compare::timerCallback() {
    if (ui_.engine().transport().playing) {         // the user has started the song
        stop();
        return;
    }
    if (sounds_) {
        const double left = take(version_).audio->seconds() - heard();
        const bool playing = ui_.engine().isPreviewing();
        if (!playing && left > 0.4) {               // somebody else has stopped it, such as the browser
            sounds_ = false;
            stop();
            return;
        }
        if (left <= 0.0) {
            if (playing && left > -0.5) return;     // the device is a little behind
            sounds_ = false;
            if (playing) stop();                    // this is another file
            else startAt(0.0);
        }
    }
    ui_.requestFrame();
    changed();
}

}  // namespace bitlody::ui::ai
