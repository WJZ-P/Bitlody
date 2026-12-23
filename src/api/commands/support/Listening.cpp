#include "api/commands/support/Listening.h"

#include "api/commands/support/Describe.h"
#include "api/commands/support/Worker.h"
#include "dsp/Filters.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>

namespace bitlody::cmd {

namespace {

constexpr double kLowestHz = 40.0, kHighestHz = 16000.0;
constexpr int kThirds = 26;                             // third octaves between the two
constexpr double kStemBytes = 6.0e8;                    // above this, tracks are rendered one after the other

double powerOf(double db) { return std::pow(10.0, db / 10.0); }
double dbOf(double power) { return power > 0.0 ? std::max(kSilenceDb, 10.0 * std::log10(power)) : kSilenceDb; }

double correlationBelow(const AudioData& audio, double hz) {
    if (audio.numChannels() < 2) return 1.0;
    dsp::Biquad l1, l2, r1, r2;
    for (auto* f : {&l1, &l2, &r1, &r2}) f->design(dsp::Biquad::Type::lowpass, hz, 0.707, 0.0, audio.sampleRate);
    double ll = 0.0, rr = 0.0, lr = 0.0, all = 0.0;
    const auto& left = audio.channels[0];
    const auto& right = audio.channels[1];
    for (std::size_t i = 0; i < left.size(); ++i) {
        const double l = l2.process(l1.process(left[i])), r = r2.process(r1.process(right[i]));
        ll += l * l;
        rr += r * r;
        lr += l * r;
        all += static_cast<double>(left[i]) * left[i] + static_cast<double>(right[i]) * right[i];
    }
    // Hardly any bass: whatever is left says nothing.
    if (ll + rr < all * 0.01 || ll <= 0.0 || rr <= 0.0) return 1.0;
    return lr / std::sqrt(ll * rr);
}

// The mean loudness of a part of the mix, from the loudness of its bars.
double meanLufs(const std::vector<double>& bars, double barSeconds, double from, double to) {
    double sum = 0.0;
    int count = 0;
    for (std::size_t i = 0; i < bars.size(); ++i) {
        const double centre = (static_cast<double>(i) + 0.5) * barSeconds;
        if (centre < from || centre >= to || bars[i] <= -70.0) continue;
        sum += powerOf(bars[i]);
        ++count;
    }
    return count > 0 ? dbOf(sum / count) : kSilenceDb;
}

// Renders and measures one step after the other. Owned by the callbacks that are under way.
class Listener : public std::enable_shared_from_this<Listener> {
public:
    Listener(Session& session, Worker& worker, ListenRequest request, CallPtr call, std::function<void(Result<HearingPtr>)> done)
        : session_(session), worker_(worker), request_(std::move(request)), call_(std::move(call)), done_(std::move(done)), hearing_(std::make_shared<Hearing>()) {
        const Project& song = *request_.project;
        const TempoMap map(song);
        barSeconds_ = map.ticksToSeconds(static_cast<double>(request_.range.start + map.barLengthAt(request_.range.start))) - map.ticksToSeconds(static_cast<double>(request_.range.start));
        hearing_->range = request_.range;
        hearing_->seconds = map.ticksToSeconds(static_cast<double>(request_.range.end)) - map.ticksToSeconds(static_cast<double>(request_.range.start));
        for (const TrackId id : request_.tracks)
            if (const Track* t = song.findTrack(id); t && t->type != TrackType::master) {
                Sounding s;
                s.track = id;
                s.name = trackName(*t);
                s.color = t->color;
                hearing_->tracks.push_back(std::move(s));
            }

        // The names of the stems are how the engine tells which is which, so they have to be unique.
        auto named = std::make_shared<Project>(song);
        for (auto& t : named->tracks) t.edit().name = t->id.str();
        named_ = named;
        // For tracks on their own the master only passes on what it gets.
        auto bare = std::make_shared<Project>(*named);
        Track& master = bare->master.edit();
        master.devices.clear();
        master.automation.clear();
        master.volumeDb = 0.0;
        master.pan = 0.0;
        bare_ = bare;

        std::size_t top = 0;
        for (const auto& t : song.tracks)
            if (!t->parent) ++top;
        stems_ = !hearing_->tracks.empty() && hearing_->seconds * 48000.0 * 8.0 * static_cast<double>(top + 1) < kStemBytes;
        for (std::size_t i = 0; i < hearing_->tracks.size(); ++i)
            if (!stems_ || song.findTrack(hearing_->tracks[i].track)->parent) alone_.push_back(i);
        steps_ = 1.0 + static_cast<double>(alone_.size());
    }

    void start() {
        auto request = makeRequest(named_);
        request.stems = stems_;
        renderSong(session_, std::move(request), stage(0), [self = shared_from_this()](Result<RenderResult> r) {
            if (!r) return self->done_(r.error());
            self->hearing_->notices = r->warnings;
            std::map<std::string, AudioData> sounds;
            for (auto& s : r->stems) sounds.emplace(s.first, std::move(s.second));
            std::vector<std::pair<Sounding*, AudioData>> jobs;
            jobs.emplace_back(&self->hearing_->mix, std::move(r->mix));
            for (std::size_t i = 0; i < self->hearing_->tracks.size(); ++i)
                if (const auto stem = sounds.find(self->hearing_->tracks[i].track.str()); stem != sounds.end() && !self->isAlone(i)) jobs.emplace_back(&self->hearing_->tracks[i], std::move(stem->second));
            self->measureAll(std::move(jobs), 0);
        });
    }

private:
    RenderRequest makeRequest(const ProjectPtr& project) const {
        auto r = rangeRequest(project, request_.range, true);
        // The end of the song rings out.
        if (request_.range.end >= request_.project->contentEnd()) r.tailSeconds = 2.0;
        return r;
    }
    bool isAlone(std::size_t index) const { return std::find(alone_.begin(), alone_.end(), index) != alone_.end(); }
    Stage stage(std::size_t step) const { return {call_, static_cast<double>(step) / steps_, (static_cast<double>(step) + 0.8) / steps_, step == 0 ? std::string("rendering") : "rendering " + hearing_->tracks[alone_[step - 1]].name}; }

    // One job per sound, so that several processors can share the work.
    void measureAll(std::vector<std::pair<Sounding*, AudioData>> jobs, std::size_t step) {
        const auto left = std::make_shared<std::size_t>(jobs.size());
        const double lead = leadInSeconds(*request_.project, makeRequest(named_), request_.range), bar = barSeconds_;
        for (auto& [target, audio] : jobs) {
            const auto sound = std::make_shared<AudioData>(std::move(audio));
            const auto measured = std::make_shared<Sounding>();
            const bool isMix = target == &hearing_->mix;
            worker_.run(
                [sound, measured, lead, bar, isMix] {
                    dropFront(*sound, lead);
                    *measured = measure(*sound, bar, isMix);
                    *sound = AudioData();
                },
                [self = shared_from_this(), target = target, measured, left, step] {
                    target->report = std::move(measured->report);
                    target->thirds = std::move(measured->thirds);
                    target->pan = measured->pan;
                    target->lowCorrelation = measured->lowCorrelation;
                    if (--*left == 0) self->next(step + 1);
                });
        }
    }

    void next(std::size_t step) {
        if (step > alone_.size()) {
            finish();
            return;
        }
        const std::size_t index = alone_[step - 1];
        auto request = makeRequest(bare_);
        request.only = {hearing_->tracks[index].track};
        renderSong(session_, std::move(request), stage(step), [self = shared_from_this(), index, step](Result<RenderResult> r) {
            if (!r) return self->done_(r.error());
            std::vector<std::pair<Sounding*, AudioData>> jobs;
            jobs.emplace_back(&self->hearing_->tracks[index], std::move(r->mix));
            self->measureAll(std::move(jobs), step);
        });
    }

    void finish() {
        Hearing& h = *hearing_;
        const Project& song = *request_.project;
        const BarTime time(song);
        h.mix.name = "mix";
        h.masking = findMasking(h.tracks);
        const auto secondsAt = [&](Tick t) { return time.map().ticksToSeconds(static_cast<double>(t)) - time.map().ticksToSeconds(static_cast<double>(h.range.start)); };
        for (const auto& m : song.markers) {
            const Span part{std::max(m.pos, h.range.start), std::min(m.pos + m.length, h.range.end)};
            if (m.length > 0 && !part.empty()) h.sections.emplace_back(m.name, meanLufs(h.mix.report.loudnessOverTime, barSeconds_, secondsAt(part.start), secondsAt(part.end)));
        }
        if (h.sections.size() < 2) h.sections.clear();      // says nothing that the mix does not say
        const auto addSilence = [&](double from, double to) {
            const auto tickAt = [&](double s) { return static_cast<Tick>(std::llround(time.map().secondsToTicks(s + time.map().ticksToSeconds(static_cast<double>(h.range.start))))); };
            const Span gap{tickAt(from), std::min(tickAt(to), h.range.end)};
            // Only whole bars count: a rest at the end of a phrase is music.
            Tick first = time.barAt(gap.start).start;
            if (first < gap.start - kTicks16th) first = time.barAt(gap.start).end;
            const Tick last = time.barAt(gap.end + kTicks16th).start;
            if (last > first) h.silences.push_back({first, last});
        };
        if (!h.mix.silent()) {
            if (h.mix.report.leadingSilence > 0.0) addSilence(0.0, h.mix.report.leadingSilence);
            for (const auto& gap : h.mix.report.gaps) addSilence(gap.start, gap.end);
            if (h.mix.report.trailingSilence > 0.0) addSilence(h.mix.report.seconds - h.mix.report.trailingSilence, h.mix.report.seconds);
        }
        done_(HearingPtr(hearing_));
    }

    Session& session_;
    Worker& worker_;
    ListenRequest request_;
    CallPtr call_;
    std::function<void(Result<HearingPtr>)> done_;
    std::shared_ptr<Hearing> hearing_;
    ProjectPtr named_, bare_;
    bool stems_ = false;
    std::vector<std::size_t> alone_;            // tracks that need a rendering of their own
    double barSeconds_ = 2.0, steps_ = 1.0;
};

}  // namespace

Sounding measure(const AudioData& audio, double barSeconds, bool withMusic) {
    Sounding s;
    dsp::AnalysisOptions options;
    options.loudnessInterval = std::max(0.1, barSeconds);
    options.rhythm = options.harmony = withMusic;
    s.report = dsp::analyse(audio, options);
    // What covers what is decided by the sum of both sides, and one channel takes half the time.
    AudioData mono;
    mono.sampleRate = audio.sampleRate;
    if (audio.numChannels() == 2) {
        mono.channels.push_back(audio.channels[0]);
        for (std::size_t i = 0; i < mono.channels[0].size(); ++i) mono.channels[0][i] = 0.5f * (mono.channels[0][i] + audio.channels[1][i]);
    }
    dsp::SpectrogramOptions thirds;
    thirds.columns = std::clamp(static_cast<int>(audio.seconds() * 10.0), 10, 1500);
    thirds.rows = kThirds;
    thirds.lowHz = kLowestHz;
    thirds.highHz = kHighestHz;
    s.thirds = dsp::spectrogram(mono.channels.empty() ? audio : mono, thirds);
    const double right = std::pow(10.0, s.report.balanceDb / 20.0);
    s.pan = (right - 1.0) / (right + 1.0);
    s.lowCorrelation = correlationBelow(audio, 120.0);
    return s;
}

std::vector<Masking> findMasking(const std::vector<Sounding>& tracks) {
    // The level of a track in each third octave while it plays, and which of them make up its sound.
    struct Shape { std::vector<double> mean; double loudest = kSilenceDb; };
    std::vector<Shape> shapes;
    const auto active = [](const Shape& shape, double level) { return level > std::max(shape.loudest - 24.0, -66.0); };
    for (const auto& t : tracks) {
        Shape shape;
        shape.mean.assign(static_cast<std::size_t>(kThirds), kSilenceDb);
        for (const float db : t.thirds.db) shape.loudest = std::max(shape.loudest, static_cast<double>(db));
        for (int row = 0; row < t.thirds.rows && !t.silent(); ++row) {
            double sum = 0.0;
            int count = 0;
            for (int column = 0; column < t.thirds.columns; ++column)
                if (const double level = t.thirds.at(column, row); active(shape, level)) {
                    sum += powerOf(level);
                    ++count;
                }
            if (count > 0) shape.mean[static_cast<std::size_t>(row)] = dbOf(sum / count);
        }
        shapes.push_back(std::move(shape));
    }
    const auto matters = [&](std::size_t track, std::size_t row) { return shapes[track].mean[row] > *std::max_element(shapes[track].mean.begin(), shapes[track].mean.end()) - 12.0; };

    std::vector<Masking> found;
    for (std::size_t a = 0; a < tracks.size(); ++a)
        for (std::size_t b = a + 1; b < tracks.size(); ++b) {
            const auto& x = tracks[a].thirds;
            const auto& y = tracks[b].thirds;
            if (tracks[a].silent() || tracks[b].silent()) continue;
            const int columns = std::min(x.columns, y.columns);
            // Neighbouring bands with the same trouble are one trouble.
            Masking run;
            int bands = 0;
            const auto close = [&] {
                if (bands > 0) {
                    run.share /= bands;
                    run.louderDb /= bands;
                    found.push_back(run);
                }
                run = {a, b};
                bands = 0;
            };
            close();
            for (std::size_t row = 0; row < static_cast<std::size_t>(kThirds); ++row) {
                int both = 0, nearby = 0;
                double difference = 0.0;
                if (matters(a, row) && matters(b, row))
                    for (int column = 0; column < columns; ++column) {
                        const double p = x.at(column, static_cast<int>(row)), q = y.at(column, static_cast<int>(row));
                        if (!active(shapes[a], p) || !active(shapes[b], q)) continue;
                        ++both;
                        difference += p - q;
                        if (std::abs(p - q) <= 6.0) ++nearby;
                    }
                const double share = both > 0 ? static_cast<double>(nearby) / both : 0.0;
                if (both < std::max(5, columns / 10) || share <= 0.4) {
                    close();
                    continue;
                }
                const double step = std::pow(kHighestHz / kLowestHz, 1.0 / kThirds), low = kLowestHz * std::pow(step, static_cast<double>(row));
                if (bands == 0) run.lowHz = low;
                run.highHz = low * step;
                run.share += share;
                run.louderDb += difference / both;
                ++bands;
            }
            close();
        }
    std::stable_sort(found.begin(), found.end(), [](const Masking& p, const Masking& q) {
        const auto weight = [](const Masking& m) { return m.share * std::log2(m.highHz / m.lowHz) * (m.lowHz < 300.0 ? 2.0 : 1.0); };     // it hurts most in the bass
        return weight(p) > weight(q);
    });
    if (found.size() > 4) found.resize(4);
    return found;
}

std::vector<TrackId> audibleTracks(const Project& project) {
    std::vector<TrackId> out;
    for (const auto& t : project.tracks)
        if (!t->parent && t->type != TrackType::fxReturn) out.push_back(t->id);
    return out;
}

void listen(Session& session, Worker& worker, ListenRequest request, const CallPtr& call, std::function<void(Result<HearingPtr>)> done) {
    std::make_shared<Listener>(session, worker, std::move(request), call, std::move(done))->start();
}

}  // namespace bitlody::cmd
