#include "ui/topbar/ExportJob.h"

#include "api/commands/support/OutputFiles.h"
#include "api/commands/support/Paths.h"
#include "dsp/Analysis.h"
#include "engine/MediaPool.h"
#include "ui/topbar/Text.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <set>

namespace bitlody::ui::topbar {

namespace {

constexpr float kRendering = 0.85f;                 // share of the whole work
constexpr double kSilentLufs = -70.0;               // nothing below counts as loudness

std::string lowered(std::string text) {
    for (char& c : text)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return text;
}

void scale(AudioData& audio, float gain) {
    for (auto& channel : audio.channels)
        for (float& sample : channel) sample *= gain;
}

std::vector<float> pictureOf(const AudioData& audio) {
    std::vector<float> picture(static_cast<std::size_t>(ExportResult::kColumns), 0.0f);
    const std::int64_t frames = audio.frames();
    for (int column = 0; column < ExportResult::kColumns; ++column) {
        const std::int64_t from = frames * column / ExportResult::kColumns, to = std::max(from + 1, frames * (column + 1) / ExportResult::kColumns);
        float highest = 0.0f;
        for (int c = 0; c < audio.numChannels(); ++c)
            for (std::int64_t i = from; i < std::min(to, frames); ++i) highest = std::max(highest, std::abs(audio.channel(c)[i]));
        picture[static_cast<std::size_t>(column)] = highest;
    }
    return picture;
}

std::string dbText(double db) { return std::string(ShortText().decimal(db, 1).view()); }

}  // namespace

bool ExportResult::isSilent() const noexcept { return lufs <= kSilentLufs; }

std::int64_t ExportResult::bytes() const noexcept {
    std::int64_t sum = 0;
    for (const File& f : files) sum += f.bytes;
    return sum;
}

struct ExportJob::Work {
    ExportOrder order;
    std::vector<std::pair<std::string, std::string>> stems;
    RenderResult audio;
    ExportResult result;
};

std::shared_ptr<ExportJob> ExportJob::start(UiContext& ui, ExportOrder order, Done done) {
    std::shared_ptr<ExportJob> job(new ExportJob(ui, std::move(order), std::move(done)));
    job->render();
    return job;
}

ExportJob::ExportJob(UiContext& ui, ExportOrder order, Done done) : ui_(ui), window_(ui.overlay), hadWindow_(ui.overlay != nullptr), order_(std::move(order)), done_(std::move(done)) {}

int ExportJob::fileCount(const Project& project, const ExportOrder& order) {
    if (!order.stems) return 1;
    return 1 + static_cast<int>(std::count_if(project.tracks.begin(), project.tracks.end(), [](const auto& t) { return !t->parent; }));
}

float ExportJob::progress() const noexcept {
    if (finished_) return 1.0f;
    return kRendering * (writing_ ? 1.0f : job_ ? std::clamp(job_->progress.load(), 0.0f, 1.0f) : 0.0f) + (1.0f - kRendering) * written_.load();
}

void ExportJob::cancel() {
    cancelled_ = true;
    if (job_) job_->cancelled = true;
}

void ExportJob::render() {
    RenderRequest request;
    request.project = ui_.doc().snapshot();
    request.start = order_.start;
    request.end = order_.end;
    request.tailSeconds = order_.tailSeconds;
    request.sampleRate = order_.sampleRate;
    request.stems = order_.stems;
    if (order_.stems) {
        // The engine tells stems apart by the names of the tracks, which need not be different: it gets the ids instead.
        auto named = std::make_shared<Project>(*request.project);
        std::set<std::string> taken;
        for (auto& t : named->tracks) {
            const std::string id = t->id.str();
            // Two names that become the same file would overwrite each other: "Lead/1" and "Lead:1", "Bass" and "bass".
            std::string name = t->name.empty() ? id : t->name;
            if (!taken.insert(lowered(fromJuce(cmd::legalFileName(name)))).second) name += " " + id;
            stems_.emplace_back(id, std::move(name));
            t.edit().name = id;
        }
        request.project = std::move(named);
    }
    job_ = ui_.engine().render(std::move(request), [self = shared_from_this()](Result<RenderResult> result) { self->rendered(std::move(result)); });
}

void ExportJob::rendered(Result<RenderResult> result) {
    if (windowIsGone()) return;
    if (!result || cancelled_) {
        ExportResult failed;
        failed.error = result ? makeError("cancelled", "The export was cancelled.") : result.error();
        return finish(std::move(failed));
    }
    writing_ = true;
    const auto work = std::make_shared<Work>();
    work->order = order_;
    work->stems = stems_;
    work->audio = std::move(*result);
    ui_.inBackground([self = shared_from_this(), work] { self->write(*work); }, [self = shared_from_this(), work] { self->finish(std::move(work->result)); });
}

void ExportJob::write(Work& work) {
    ExportResult& result = work.result;
    AudioData& mix = work.audio.mix;
    dsp::AnalysisOptions options;
    options.rhythm = options.harmony = false;
    options.loudnessInterval = 0.0;
    const auto report = dsp::analyse(mix, options);
    result.seconds = report.seconds;
    result.lufs = report.integratedLufs;
    result.truePeakDb = report.truePeakDb;
    for (std::size_t i = 0; i < work.audio.warnings.size(); ++i) result.warnings.emplace_back(work.audio.warnings[i], work.audio.warningsZh[i]);

    if (result.isSilent()) {
        result.warnings.emplace_back("There is nothing to hear in it.", "这段里没有任何声音。");
    } else if (work.order.level != ExportOrder::Level::asItIs) {
        const double room = ExportOrder::kCeilingDb - result.truePeakDb;
        const double wish = work.order.level == ExportOrder::Level::peak ? room : work.order.lufs - result.lufs;
        result.gainDb = std::min(wish, room);
        result.lufs += result.gainDb;
        result.truePeakDb += result.gainDb;
        const float gain = static_cast<float>(std::pow(10.0, result.gainDb / 20.0));
        scale(mix, gain);
        for (auto& stem : work.audio.stems) scale(stem.second, gain);               // together they still make the mix
        if (wish > room + 0.05)
            result.warnings.emplace_back("Only " + dbText(result.lufs) + " LUFS: louder, the peaks would go over " + dbText(ExportOrder::kCeilingDb) + " dB. A limiter on the master makes room.",
                                         "只到 " + dbText(result.lufs) + " LUFS：再响峰值就超过 " + dbText(ExportOrder::kCeilingDb) + " dB 了。在主控上加一个限制器可以腾出空间。");
    } else if (result.truePeakDb > 0.0 && work.order.format != "wav32") {
        result.warnings.emplace_back("It is distorted: the peaks go " + dbText(result.truePeakDb) + " dB over full scale. Turn the master down, or choose a level here.",
                                     "有削波失真：峰值超出满刻度 " + dbText(result.truePeakDb) + " dB。请调低主控，或在这里选一个响度。");
    }
    result.picture = pictureOf(mix);
    written_ = 0.3f;

    const juce::File& wanted = work.order.file;
    const float files = static_cast<float>(1 + work.audio.stems.size());
    std::vector<juce::File> fresh;                      // did not replace anything: go when the user changes his mind
    const auto put = [&](AudioData& audio, const std::string& track, const juce::File& place) {
        if (cancelled_) {
            result.error = makeError("cancelled", "The export was cancelled.");
            return false;
        }
        const juce::File file = work.order.replace ? place : cmd::unusedFile(place);
        const bool isNew = !file.exists();
        if (const auto done = writeAudioFile(audio, file, work.order.format); !done) {
            result.error = done.error();
            return false;
        }
        if (isNew) fresh.push_back(file);
        result.files.push_back({track, file, file.getSize()});
        audio = AudioData();
        written_ = 0.3f + 0.7f * static_cast<float>(result.files.size()) / files;
        return true;
    };
    bool complete = put(mix, {}, wanted);
    // Stems are called after the file the mix has got, so that the files of one export stay together.
    const juce::File named = result.files.empty() ? wanted : result.files.front().file;
    for (auto& [id, audio] : work.audio.stems) {
        if (!complete) break;
        const auto stem = std::find_if(work.stems.begin(), work.stems.end(), [&, &wantedId = id](const auto& s) { return s.first == wantedId; });
        const std::string track = stem == work.stems.end() ? id : stem->second;
        complete = put(audio, track, named.getSiblingFile(named.getFileNameWithoutExtension() + " - " + cmd::legalFileName(track) + named.getFileExtension()));
    }
    if (complete && cancelled_) {
        result.error = makeError("cancelled", "The export was cancelled.");
        complete = false;
    }
    if (!complete) {
        for (const auto& file : fresh) file.deleteFile();
        result.files.clear();
    }
    work.audio = RenderResult();                        // may be a gigabyte
}

void ExportJob::finish(ExportResult result) {
    finished_ = true;
    if (const auto done = std::exchange(done_, nullptr)) done(result);
}

}  // namespace bitlody::ui::topbar
