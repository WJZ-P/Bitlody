#include "ui/browser/Audition.h"

#include "api/ErrorText.h"
#include "engine/media/AudioFiles.h"
#include "engine/media/Peaks.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

namespace bitlody::ui::browser {

namespace {

constexpr std::size_t kMostKept = 32;
constexpr double kLongestRest = 90.0;               // seconds behind the place somebody clicked
constexpr double kPatience = 0.3;                   // seconds after the calculated end; then the engine is not playing at all
constexpr double kMostSilence = 1.5;                // seconds in which a file of unknown length has to begin
constexpr float kSilence = 1.0e-4f;
constexpr const char* kFolderPrefix = "Bitlody-audition-";

float loudest(const AudioData& audio) {
    float peak = 0.0f;
    for (const auto& channel : audio.channels)
        for (const float v : channel) peak = std::max(peak, std::abs(v));
    return peak;
}

// The rest of a file from a position on, because the engine plays files from their start.
bool writeRest(const juce::File& from, double seconds, const juce::File& to) {
    const auto reader = engine::openAudioFile(from);
    if (reader == nullptr || reader->sampleRate <= 0.0) return false;
    const auto start = static_cast<juce::int64>(seconds * reader->sampleRate);
    const auto frames = std::min<juce::int64>(reader->lengthInSamples - start, static_cast<juce::int64>(kLongestRest * reader->sampleRate));
    if (frames <= 0) return false;
    AudioData rest = AudioData::silence(reader->numChannels > 1 ? 2 : 1, frames, reader->sampleRate);
    float* lanes[2] = {rest.channels.front().data(), rest.channels.back().data()};
    juce::AudioBuffer<float> buffer(lanes, rest.numChannels(), static_cast<int>(frames));
    if (!reader->read(&buffer, 0, static_cast<int>(frames), start, true, true)) return false;
    return static_cast<bool>(writeAudioFile(rest, to, "wav32"));
}

// Files of a run that was cut off. The folder of another Bitlody that is running now is younger than a day.
void removeLeftovers(const juce::File& temp) {
    const auto yesterday = juce::Time::getCurrentTime() - juce::RelativeTime::days(1);
    for (const auto& f : temp.findChildFiles(juce::File::findDirectories, false, juce::String(kFolderPrefix) + "*"))
        if (f.getLastModificationTime() < yesterday) f.deleteRecursively();
}

}  // namespace

Audition::Audition(UiContext& context) : ui_(context) {
    const auto temp = juce::File::getSpecialLocation(juce::File::tempDirectory);
    folder_ = temp.getChildFile(kFolderPrefix + juce::Uuid().toDashedString());
    worker_.run([temp] { removeLeftovers(temp); }, [] {});
}

Audition::~Audition() {
    if (job_ != nullptr) job_->cancelled = true;
    if (state_ == State::playing) ui_.engine().stopPreview();
    alive_.reset();
    folder_.deleteRecursively();
}

juce::File Audition::newFile() {
    folder_.createDirectory();
    return folder_.getChildFile(juce::String(++files_) + ".wav");
}

// ------------------------------------------------------------------------------------------ requests
void Audition::begin(std::string key, State state) {
    ++number_;
    if (job_ != nullptr) job_->cancelled = true;
    job_.reset();
    if (state_ == State::playing && state != State::playing) ui_.engine().stopPreview();     // a new file takes over by itself, with a short fade
    if (bareKey(key) != key_) {
        key_ = std::string(bareKey(key));
        shown_ = {};
    }
    problem_.clear();
    state_ = state;
    cutting_ = false;
    preparing_ = -1.0;
    ui_.requestFrame();
}

void Audition::playFile(std::string key, const juce::File& file, double seconds) {
    begin(std::move(key), State::playing);
    shown_ = {};
    shown_.file = file;
    shown_.seconds = seconds;
    start(file);
    changed();
}

void Audition::playPhrase(std::string key, Phrase phrase, std::string context) {
    begin(std::move(key), State::preparing);
    render(std::move(phrase), std::move(context));
}

void Audition::playPhrase(std::string key, std::function<Result<Phrase>()> make, std::string context) {
    begin(std::move(key), State::preparing);
    const auto phrase = std::make_shared<std::optional<Result<Phrase>>>();
    worker_.run([make = std::move(make), phrase] { phrase->emplace(make()); }, [this, phrase, context = std::move(context), number = number_] {
        if (number != number_) return;
        if (**phrase) render(std::move((*phrase)->value()), context);
        else fail(key_, errorText((*phrase)->error(), ui_.chinese));
    });
    changed();
}

void Audition::fail(std::string key, std::string problem) {
    begin(std::move(key), State::failed);
    problem_ = std::move(problem);
    changed();
}

void Audition::stop() {
    if (!isBusy()) return;
    begin(key_, State::idle);
    changed();
}

void Audition::render(Phrase phrase, std::string context) {
    const auto it = std::find_if(kept_.begin(), kept_.end(), [&](const Rendered& r) { return !context.empty() && r.key == key_ && r.context == context; });
    if (it != kept_.end()) {
        kept_.splice(kept_.begin(), kept_, it);
        play(kept_.front());
        return;
    }
    RenderRequest request;
    request.project = std::make_shared<const Project>(std::move(phrase.project));
    request.tailSeconds = phrase.tailSeconds;
    request.sampleRate = std::max(8000.0, ui_.engine().sampleRate());
    changed();
    const int number = number_;
    auto job = ui_.engine().render(std::move(request), [this, number, context = std::move(context), alive = std::weak_ptr<int>(alive_)](Result<RenderResult> result) {
        if (alive.expired() || number != number_) return;
        job_.reset();
        if (!result) fail(key_, errorText(result.error(), ui_.chinese));
        else store(std::make_shared<RenderResult>(std::move(*result)), context);
    });
    if (number == number_ && state_ == State::preparing) job_ = std::move(job);     // it may have answered at once
}

void Audition::store(const std::shared_ptr<RenderResult>& result, std::string context) {
    const auto rendered = std::make_shared<Rendered>();
    rendered->key = key_;
    rendered->context = std::move(context);
    rendered->file = newFile();
    worker_.run([result, rendered] {
        rendered->seconds = result->mix.seconds();
        rendered->silent = loudest(result->mix) < kSilence;
        if (rendered->silent) return;
        rendered->peaks = engine::peaksOf(result->mix);
        if (!writeAudioFile(result->mix, rendered->file, "wav32")) rendered->seconds = 0.0;
    }, [this, rendered, warnings = ui_.chinese ? result->warningsZh : result->warnings, number = number_] {
        if (!rendered->silent && rendered->seconds > 0.0) {
            kept_.push_front(*rendered);
            forgetOldest();
        }
        if (number != number_) return;
        if (rendered->silent || rendered->seconds > 0.0) play(*rendered);        // a silent one says why nothing can be heard
        else fail(key_, ui_.tr("There is no room for temporary files.", "临时文件写不进去，磁盘可能满了。"));
        if (!warnings.empty()) problem_ = warnings.front();
    });
}

void Audition::forgetOldest() {
    while (kept_.size() > kMostKept) {
        const juce::File file = kept_.back().file;
        kept_.pop_back();
        if (file != shown_.file) file.deleteFile();
    }
}

// -------------------------------------------------------------------------------------------- playing
void Audition::play(const Rendered& sound) {
    if (sound.silent) {
        fail(key_, ui_.tr("Makes no sound yet: load a sample into it first.", "还没有声音：先给它载入采样。"));
        return;
    }
    shown_ = sound;
    state_ = State::playing;
    start(shown_.file);
    changed();
}

void Audition::start(const juce::File& file) {
    offset_ = 0.0;
    since_ = -1.0;
    heard_ = cutting_ = false;
    ui_.engine().previewFile(file, volume_);
    ui_.requestFrame();
}

void Audition::seek(float position) {
    if (shown_.file == juce::File() || shown_.seconds <= 0.0) return;
    const double from = std::clamp(static_cast<double>(position), 0.0, 1.0) * shown_.seconds;
    const Rendered sound = shown_;
    begin(key_, State::playing);
    shown_ = sound;
    if (from < 0.02) {
        start(shown_.file);
        changed();
        return;
    }
    offset_ = std::min(from, shown_.seconds - 0.01);
    since_ = -1.0;
    heard_ = false;
    cutting_ = true;
    ui_.engine().stopPreview();
    const auto worked = std::make_shared<bool>(false);
    const auto rest = newFile();
    worker_.run([source = shown_.file, rest, worked, seconds = offset_] { *worked = writeRest(source, seconds, rest); }, [this, rest, worked, number = number_] {
        if (number == number_ && *worked) {
            cutting_ = false;
            since_ = -1.0;
            ui_.engine().previewFile(rest, volume_);
        } else if (number == number_) {
            stop();
        }
    }, true);
    changed();
}

void Audition::setVolume(double db) {
    if (db == volume_) return;
    const auto at = progress();
    volume_ = db;
    if (at) seek(*at);                      // the engine has no volume that can be changed on the way
}

std::optional<float> Audition::progress() const {
    if (state_ != State::playing || shown_.seconds <= 0.0) return std::nullopt;
    const double now = offset_ + (since_ < 0.0 ? 0.0 : ui_.now - since_);
    return static_cast<float>(std::clamp(now / shown_.seconds, 0.0, 1.0));
}

double Audition::waitingFor() const noexcept { return state_ == State::preparing && preparing_ >= 0.0 ? ui_.now - preparing_ : 0.0; }

void Audition::tick() {
    if (!isBusy()) return;
    ui_.requestFrame();
    if (state_ == State::preparing) {
        if (preparing_ < 0.0) preparing_ = ui_.now;
        return;
    }
    if (cutting_) return;
    if (since_ < 0.0) since_ = ui_.now;
    const bool sounds = ui_.engine().isPreviewing();
    const double played = ui_.now - since_;
    const bool over = shown_.seconds > 0.0 ? offset_ + played > shown_.seconds + kPatience : !heard_ && !sounds && played > kMostSilence;
    if ((heard_ && !sounds) || over) {
        if (sounds) ui_.engine().stopPreview();
        ++number_;
        state_ = State::idle;
        changed();
    }
    heard_ |= sounds;
}

}  // namespace bitlody::ui::browser
