// The drum machine: parameters, voice handling, output stage and description. The sounds are recipes
// in DrumKits.cpp, one hit is in DrumVoice.h.
//
// DeviceVisuals::values: level of each pad (0..1) in the order of drumPads(), to let pads light up.
#include "devices/chip/ChipInstruments.h"
#include "devices/chip/Common.h"
#include "devices/chip/DrumSound.h"
#include "devices/chip/DrumState.h"
#include "devices/chip/DrumVoice.h"
#include "devices/chip/Presets.h"
#include "devices/chip/Room.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody {

namespace {

using namespace chip;

enum Param { pKit, pTune, pDecay, pHumanize, pKickLevel, pSnareLevel, pHatsLevel, pTomsLevel, pPercLevel, pDrive, pRoom, pVolume, pCount };

const std::vector<ParamSpec>& paramTable() {
    static const std::vector<ParamSpec> table = [] {
        std::vector<ParamSpec> t(pCount);
        t[pKit] = ParamSpec::choice("kit", "Kit", "鼓组", {"8-bit", "808", "909", "Lo-fi", "Acoustic", "Industrial", "Toy"}, 0, {"8 位", "808", "909", "低保真", "原声", "工业", "玩具"})
            .in("Kit", "鼓组").tip("Sound of all pads. The settings of single pads in the device state apply on top and stay when the kit changes.");
        t[pTune] = ParamSpec::linear("tune", "Tune", "音高", -12, 12, 0, "st").in("Kit", "鼓组").tip("Pitch of the whole kit.");
        t[pDecay] = ParamSpec::percent("decay", "Decay", "衰减", 100, 20, 300).in("Kit", "鼓组").tip("Length of all drums: below 100% tight and dry, above boomy.");
        t[pHumanize] = ParamSpec::percent("humanize", "Humanize", "人性化", 10).in("Kit", "鼓组").tip("Small random changes of level, pitch, brightness and timing, so that no two hits are the same. Timing moves by up to 12 ms.");
        t[pKickLevel] = ParamSpec::db("level_kick", "Kick", "底鼓", -48, 12, 0).in("Levels", "音量").tip("Volume of the kick.");
        t[pSnareLevel] = ParamSpec::db("level_snare", "Snare", "军鼓", -48, 12, 0).in("Levels", "音量").tip("Volume of snare, clap and rim.");
        t[pHatsLevel] = ParamSpec::db("level_hats", "Hats", "镲片", -48, 12, 0).in("Levels", "音量").tip("Volume of hi-hats, crash and ride.");
        t[pTomsLevel] = ParamSpec::db("level_toms", "Toms", "嗵鼓", -48, 12, 0).in("Levels", "音量").tip("Volume of the toms.");
        t[pPercLevel] = ParamSpec::db("level_perc", "Percussion", "打击乐", -48, 12, 0).in("Levels", "音量").tip("Volume of cowbell, shaker, claves and the two free pads.");
        t[pDrive] = ParamSpec::percent("drive", "Drive", "驱动", 0).in("Output", "输出").tip("Saturation of the whole kit: glues the drums together and makes them louder, up to distortion.");
        t[pRoom] = ParamSpec::percent("room", "Room", "房间", 0).in("Output", "输出").tip("Amount of a small, lively room around the drums.");
        t[pVolume] = ParamSpec::db("volume", "Volume", "音量", -48, 12, 0).in("Output", "输出").tip("Output level.");
        return t;
    }();
    return table;
}

class DrumMachine final : public DeviceProcessor {
public:
    DrumMachine() : blep_(BlepTable::instance()), standard_(parseDrumState(Json(), {})), pads_(&standard_) {
        for (std::size_t i = 0; i < params_.size(); ++i) params_[i] = static_cast<float>(paramTable()[i].def);
    }

    void prepare(double sampleRate, int) override {
        rate_ = sampleRate;
        std::uint32_t seed = 0x3D2C1B0Au;
        for (auto& v : voices_) v.prepare(sampleRate, blep_, seed += 0x9E3779B9u);
        for (auto& g : groups_) g.prepare(sampleRate, 5.0);
        volume_.prepare(sampleRate, 5.0);
        smoothing_ = approachAmount(0.005, sampleRate);
        for (auto& d : dc_) d.prepare(sampleRate);
        room_.prepare(sampleRate);
        update();
        reset();
    }

    void setState(const Json& state, const DeviceHost& host) override {
        AudioDataPtr old;
        while (retired_.pop(old)) old.reset();
        auto next = std::make_unique<const DrumState>(parseDrumState(state, host));
        double longest = 1.0, sample = 0.0;
        for (const auto& pad : next->pads) {
            longest = std::max(longest, static_cast<double>(pad.decay));
            if (pad.sample) sample = std::max(sample, pad.sample->seconds() * std::exp2(-pad.tune / 12.0));
        }
        longestPad_.store(longest, std::memory_order_relaxed);
        longestSample_.store(sample, std::memory_order_relaxed);
        state_.publish(std::move(next));
    }

    void setParam(int index, float value) override {
        if (index < 0 || index >= pCount) return;
        params_[static_cast<std::size_t>(index)] = value;
        dirty_ = true;
    }

    void reset() noexcept override {
        for (auto& v : voices_) v.silence();
        releaseSamples();
        if (dirty_) update();
        random_ = dsp::Random(0x6B8B4567u);
        for (auto& d : dc_) d.reset();
        settle();
        monitor_.reset();
    }

    void process(const ProcessInfo& info, EventBuffer& events, float* left, float* right) noexcept override {
        if (const DrumState* s = state_.current()) pads_ = s;
        const bool asleep = monitor_.asleep();
        std::fill_n(left, info.frames, 0.0f);
        std::fill_n(right, info.frames, 0.0f);
        if (asleep && events.empty()) return;
        if (dirty_) update();
        if (asleep) settle();

        splitAtEvents(events, info.frames,
            [&](int from, int count) {
                render(left + from, right + from, count);
                finish(left + from, right + from, count);
            },
            [&](const Event& e) { handle(e); });
        releaseSamples();

        std::array<float, kDrumPads> levels{};
        int active = 0;
        for (const auto& v : voices_) {
            if (!v.active()) continue;
            ++active;
            auto& level = levels[static_cast<std::size_t>(v.pad())];
            level = std::max(level, v.level());
        }
        for (std::size_t i = 0; i < levels.size(); ++i) visuals.values[i].store(levels[i], std::memory_order_relaxed);
        monitor_.publish(visuals, left, right, info.frames, active);
    }

    double tailSeconds() const noexcept override {
        const double synth = kitSeconds_.load(std::memory_order_relaxed) * longestPad_.load(std::memory_order_relaxed);
        const double sample = longestSample_.load(std::memory_order_relaxed) * sampleStretch_.load(std::memory_order_relaxed);
        return std::max(synth, sample) + 0.5;           // and the room
    }

private:
    static constexpr int kSlice = 64;
    static constexpr std::size_t kGroups = 5;

    void update() noexcept {
        dirty_ = false;
        kit_ = std::clamp(static_cast<int>(params_[pKit] + 0.5f), 0, kDrumKits - 1);
        for (std::size_t g = 0; g < kGroups; ++g) groups_[g].set(static_cast<float>(dbToGain(params_[pKickLevel + g])));
        driveTarget_ = params_[pDrive] * 0.01f;
        roomTarget_ = params_[pRoom] * params_[pRoom] * 1.0e-4f;
        volume_.set(static_cast<float>(dbToGain(params_[pVolume])));
        float longest = 0.0f;
        for (int i = 0; i < kDrumPads; ++i) longest = std::max({longest, drumSound(kit_, i).toneMs, drumSound(kit_, i).noiseMs});
        kitSeconds_.store(longest * 0.001 * params_[pDecay] * 0.01, std::memory_order_relaxed);
        sampleStretch_.store(std::exp2(-params_[pTune] / 12.0), std::memory_order_relaxed);
    }
    // While nothing sounds everything may jump to its setting.
    void settle() noexcept {
        for (auto& g : groups_) g.snap();
        volume_.snap();
        drive_ = driveTarget_;
        roomAmount_ = roomTarget_;
        room_.reset();
        hush_ = false;
    }

    void handle(const Event& e) noexcept {
        switch (e.type) {
            case Event::Type::noteOn:
                if (const int pad = pads_->padOfNote[static_cast<std::size_t>(e.pitch & 127)]; pad >= 0) hit(pad, e.value);
                break;
            case Event::Type::allNotesOff:      // drums ring out by themselves, but a long recording should stop
                for (auto& v : voices_)
                    if (v.active() && v.playsSample()) v.fadeOut(0.03);
                break;
            case Event::Type::allSoundOff:
                for (auto& v : voices_)
                    if (v.active()) v.fadeOut(0.002);
                hush_ = roomAmount_ > 0.0f;
                break;
            case Event::Type::noteOff:
            case Event::Type::control:
            case Event::Type::pitchBend:
            case Event::Type::pressure: break;
        }
    }

    void hit(int pad, float velocity) noexcept {
        const DrumPad& settings = pads_->pads[static_cast<std::size_t>(pad)];
        const bool cymbal = drumPads()[static_cast<std::size_t>(pad)].group == DrumGroup::hats;
        for (auto& v : voices_) {
            if (!v.active()) continue;
            if (v.pad() == pad) v.fadeOut(cymbal ? 0.04 : 0.006);               // the same drum struck again
            else if (settings.choke != 0 && v.chokeGroup() == settings.choke) v.fadeOut(0.008);
        }
        DrumVoice& voice = freeVoice();
        const float loose = params_[pHumanize] * 0.01f;
        DrumHit h;
        h.pad = pad;
        h.sound = &drumSound(kit_, pad);
        h.settings = &settings;
        h.velocity = std::clamp(velocity * (1.0f + 0.3f * loose * random_.bipolar()), 0.02f, 1.0f);
        h.tune = params_[pTune] + 0.5f * loose * random_.bipolar();
        h.decay = params_[pDecay] * 0.01f;
        h.bright = 0.4f * loose * random_.bipolar();
        h.delay = static_cast<int>(0.012 * loose * random_.unit() * rate_);
        voice.start(h);
    }

    // A silent voice, or the quietest one that is already fading out.
    DrumVoice& freeVoice() noexcept {
        DrumVoice* best = &voices_.front();
        float bestScore = 1.0e9f;
        for (auto& v : voices_) {
            if (!v.active()) { best = &v; break; }
            const float score = v.level() + (v.fading() ? 0.0f : 10.0f);
            if (score < bestScore) { bestScore = score; best = &v; }
        }
        best->silence();
        letGo(best->takeSample());
        return *best;
    }

    // Lets go of an audio file without ever freeing it on this thread: either the current state
    // still owns it, or it goes back to the thread that calls setState(). Between two calls of
    // setState() every voice returns at most two outdated files, so the queue cannot overflow.
    void letGo(AudioDataPtr sample) noexcept {
        if (!sample) return;
        for (const auto& pad : pads_->pads)
            if (pad.sample == sample) return;
        retired_.push(std::move(sample));
    }
    void releaseSamples() noexcept {
        for (auto& v : voices_)
            if (!v.active() && v.playsSample()) letGo(v.takeSample());
    }

    void render(float* left, float* right, int frames) noexcept {
        for (int done = 0; done < frames;) {
            const int count = std::min(frames - done, kSlice);
            std::array<std::array<float, kSlice>, kGroups> gain;
            for (std::size_t g = 0; g < kGroups; ++g)
                for (int i = 0; i < count; ++i) gain[g][static_cast<std::size_t>(i)] = groups_[g].next();
            for (auto& v : voices_)
                if (v.active()) v.render(left + done, right + done, gain[static_cast<std::size_t>(drumPads()[static_cast<std::size_t>(v.pad())].group)].data(), count);
            done += count;
        }
    }

    void finish(float* left, float* right, int frames) noexcept {
        for (int i = 0; i < frames; ++i) {
            float l = dc_[0].process(left[i]), r = dc_[1].process(right[i]);
            approach(drive_, driveTarget_, smoothing_);
            if (approach(roomAmount_, hush_ ? 0.0f : roomTarget_, smoothing_) && roomAmount_ == 0.0f) {
                room_.reset();                  // or its echo would wait for the next time
                hush_ = false;
            }
            if (drive_ > 0.0f) {
                // Harder and harder into the soft clipper; the make-up gain keeps the peaks about where they were.
                const float push = 1.5f + 13.5f * drive_ * drive_, makeUp = (1.0f + 0.5f * drive_) / std::sqrt(push), blend = std::min(1.0f, 5.0f * drive_);
                l += blend * (dsp::softClip(l * push) * makeUp - l);
                r += blend * (dsp::softClip(r * push) * makeUp - r);
            }
            if (roomAmount_ > 0.0f) {
                const auto wet = room_.process(l, r);
                l += roomAmount_ * wet.left;
                r += roomAmount_ * wet.right;
            }
            const float volume = volume_.next();
            left[i] = l * volume;
            right[i] = r * volume;
        }
    }

    const BlepTable& blep_;
    const DrumState standard_;                  // until the first setState()
    Handover<DrumState> state_;
    const DrumState* pads_;
    SpscQueue<AudioDataPtr, 128> retired_;      // audio thread -> setState()
    std::array<float, pCount> params_{};
    bool dirty_ = true;
    double rate_ = 48000.0;
    int kit_ = 0;
    std::array<DrumVoice, 32> voices_;
    std::array<Smoothed, kGroups> groups_;
    Smoothed volume_;
    float smoothing_ = 1.0f;                    // approach() amount per sample
    float drive_ = 0.0f, driveTarget_ = 0.0f, roomAmount_ = 0.0f, roomTarget_ = 0.0f;
    bool hush_ = false;                         // "all sound off": the room closes until its echo is gone
    std::array<dsp::DcBlocker, 2> dc_;
    Room room_;
    dsp::Random random_;
    OutputMonitor monitor_;
    std::atomic<double> kitSeconds_{0.0}, longestPad_{1.0}, longestSample_{0.0}, sampleStretch_{1.0};      // for tailSeconds()
};

}  // namespace

DeviceSpec drumMachineSpec() {
    DeviceSpec s;
    s.type = "drums";
    s.name = "Drum Machine";
    s.nameZh = "鼓机";
    s.kind = DeviceKind::instrument;
    s.category = "Drums";
    s.categoryZh = "鼓";
    s.icon = "drum";
    s.help = "Sixteen pads on the General MIDI drum notes (36 kick, 38 snare, 42 closed hat, 46 open hat...), synthesised in seven kits from 8-bit console and 808/909 to acoustic, industrial and toy. "
             "Every pad can be tuned, shaped or replaced by an audio file in the device state; note length does not matter.";
    s.params = paramTable();
    s.presets = drumPresets();
    s.stateHelp = drumStateHelp();
    s.noteNames = [](const Json& state) {
        std::vector<std::pair<int, std::string>> names;
        const auto settings = drumPadSettings(state);
        for (std::size_t i = 0; i < settings.size(); ++i) names.emplace_back(settings[i].note, settings[i].name.empty() ? drumPads()[i].name : settings[i].name);
        return names;
    };
    s.create = [] { return std::make_unique<DrumMachine>(); };
    return s;
}

}  // namespace bitlody
