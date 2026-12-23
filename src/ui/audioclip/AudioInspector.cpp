#include "ui/audioclip/AudioInspector.h"

#include "ui/Overlay.h"
#include "ui/controls/Paint.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui::audioclip {

namespace fonts = gfx::fonts;

namespace {

constexpr int kPad = 10, kGap = 6;

ParamSpec gainSpec() {
    ParamSpec s = ParamSpec::db("gain", "Gain", "增益", kSilenceDb, 24.0, 0.0);
    s.curve = ParamSpec::Curve::fader;                          // 0 dB is in the middle
    return s;
}

std::string msText(double ms) { return ms >= 1000.0 ? edit::numberText(ms / 1000.0, 2) + " s" : edit::numberText(ms, 0) + " ms"; }

}  // namespace

AudioInspector::AudioInspector(UiContext& context, AudioModel& model)
    : View(context),
      model_(model),
      gain_(context, gainSpec()),
      pitch_(context, ParamSpec::whole("pitch", "Pitch", "移调", -24, 24, 0, "st")),
      fine_(context, ParamSpec::linear("fine", "Fine", "微调", -50.0, 50.0, 0.0, "ct")),
      fadeIn_(context, ParamSpec::linear("fade_in", "Fade in", "淡入", 0.0, 1000.0, 0.0, "ms")),
      fadeOut_(context, ParamSpec::linear("fade_out", "Fade out", "淡出", 0.0, 1000.0, 0.0, "ms")),
      bpm_(context, ParamSpec::linear("bpm", "File tempo", "素材速度", 10.0, 999.0, 120.0)),
      mode_(context, {{"off", {}, {"Own speed", "原速"}, {"Plays at its own speed, whatever the tempo of the song is", "按自己的速度播放，不跟随歌曲"}},
                      {"repitch", {}, {"Tape", "变调"}, {"Follows the tempo like a tape: pitch changes with speed", "跟随速度，音高一起变，像磁带"}},
                      {"stretch", {}, {"Stretch", "不变调"}, {"Follows the tempo and keeps its pitch", "跟随速度，音高不变"}}}),
      half_(context, Caption{"\xC3\xB7""2"}),
      twice_(context, Caption{"\xC3\x97""2"}),
      detect_(context, Caption{}, "ear"),
      reverse_(context, {"Reverse", "反转"}, "arrow-bend-up-left"),
      normalise_(context, {"Normalise", "归一化"}, "arrow-line-up"),
      slices_(context),
      by_(context, {{{"Attacks", "瞬态"}, {}, "transients"}, {{"Bars", "每小节"}, {}, "bar"}, {{"Beats", "每拍"}, {}, "beat"}, {{"1/8"}, {}, "eighth"}, {{"1/16"}, {}, "sixteenth"}}),
      sensitivity_(context, ParamSpec::percent("sensitivity", "Sensitivity", "灵敏度", 50.0)),
      toClips_(context, {"To clips", "切成片段"}, "scissors"),
      toSampler_(context, {"To sampler", "放进采样器"}, "piano-keys") {
    id = "audio.inspector";
    bind(gain_, "Clip gain", "片段增益", [](edit::ClipChanges& c, double v) { c.gainDb = std::round(v * 10.0) / 10.0; });
    bind(pitch_, "Transpose clip", "片段移调", [this](edit::ClipChanges& c, double v) {
        const double rest = model_.clip() ? model_.clip()->audio.semitones - whole_ : 0.0;
        whole_ = v;
        c.semitones = std::clamp(v + rest, -24.0, 24.0);
    });
    bind(fine_, "Tune clip", "片段微调", [this](edit::ClipChanges& c, double v) { c.semitones = std::clamp(whole_ + std::round(v) / 100.0, -24.0, 24.0); });
    gain_.setTip({"Gain of the clip, before the track\nDrag, wheel or type; double-click: 0 dB", "片段增益，在轨道之前\n拖动、滚轮或输入；双击回到 0 dB"});
    pitch_.setTip({"Transposes the clip in semitones", "按半音移调"});
    fine_.setTip({"Fine tuning in cents", "按音分微调"});

    const auto fade = [this](NumberField& field, bool in) {
        field.steps = {5.0};
        field.font = fonts::small;
        field.format = [](double v) { return v < 0.5 ? std::string("0 ms") : msText(v); };
        field.onChange = [this, in](double v) { setFade(in, v); };
        field.onEnd = [this] { model_.gesture.end(); };
        field.setTip(in ? Caption{"Length of the fade in", "淡入长度"} : Caption{"Length of the fade out", "淡出长度"});
    };
    fade(fadeIn_, true);
    fade(fadeOut_, false);

    mode_.onChange = [this](int i) { setMode(static_cast<StretchMode>(i)); };
    bpm_.steps = {1.0, 0.01};
    bpm_.font = fonts::small;
    bpm_.format = [this](double v) { return model_.clip() && model_.clip()->audio.bpm <= 0.0 ? std::string(ui.tr("--", "未知")) : edit::numberText(v, 2); };
    bpm_.onChange = [this](double v) { setBpm(v); };
    bpm_.onEnd = [this] { model_.gesture.end(); };
    bpm_.setTip({"Tempo of the recording: when it is right, the clip follows the song", "素材本身的速度：填对了才能跟上歌曲"});
    half_.onClick = [this] { setBpm(model_.clip()->audio.bpm / 2.0); model_.gesture.end(); };
    twice_.onClick = [this] { setBpm(model_.clip()->audio.bpm * 2.0); model_.gesture.end(); };
    half_.setTip({"Half the tempo", "速度减半"});
    twice_.setTip({"Double the tempo", "速度加倍"});
    detect_.onClick = [this] { setBpm(model_.foundBpm()); model_.gesture.end(); };

    reverse_.toggles = true;
    reverse_.onToggle = [this](bool on) {
        edit::ClipChanges c;
        c.reversed = on;
        model_.changeNow(on ? ui.tr("Reverse clip", "反转片段") : ui.tr("Play clip forwards", "取消反转"), c);
    };
    reverse_.setTip({"Plays the same part of the recording backwards", "把同一段素材倒着播放"});
    normalise_.onClick = [this] { turnToPeak(-1.0); };
    normalise_.onMenu = [this](float x, float y) { if (ui.overlay != nullptr) ui.overlay->showContextMenu(normaliseMenu(), normalise_, x, y); };
    normalise_.setTip({"Sets the gain so that the loudest peak is at -1 dB\nRight-click for other levels", "调整增益，让最高峰值到 -1 dB\n右键选其他电平"});

    slices_.onToggle = [this](bool on) {
        model_.showsCuts = on;
        requestFrame();
    };
    slices_.setTip({"Shows where the clip can be sliced\nDouble-click in the wave adds or removes a slice", "显示切点\n在波形上双击可增减切点"});
    by_.onChange = [this](int i) { model_.setCutBy(static_cast<AudioModel::CutBy>(i)); };
    by_.setTip({"Where to cut", "按什么切"});
    sensitivity_.onChange = [this](double v) { model_.setSensitivity(v / 100.0); };
    sensitivity_.setTip({"How weak an attack may be to count", "多弱的起音也算"});
    toClips_.onClick = [this] { if (onSliceToClips) onSliceToClips(); };
    toClips_.setTip({"Cuts the clip at every slice", "在每个切点把片段切开"});
    toSampler_.onClick = [this] { if (onSliceToSampler) onSliceToSampler(); };
    toSampler_.setTip({"Puts every slice on a key of a sampler, on a new track that plays them in the old order", "每片放到采样器的一个键上，新轨道按原顺序演奏"});

    gain_.id = "audio.gain";
    pitch_.id = "audio.pitch";
    fine_.id = "audio.fine";
    fadeIn_.id = "audio.fade_in";
    fadeOut_.id = "audio.fade_out";
    bpm_.id = "audio.bpm";
    mode_.id = "audio.stretch";
    half_.id = "audio.half";
    twice_.id = "audio.twice";
    detect_.id = "audio.detect";
    reverse_.id = "audio.reverse";
    normalise_.id = "audio.normalise";
    slices_.id = "audio.slices";
    by_.id = "audio.slice_by";
    sensitivity_.id = "audio.sensitivity";
    toClips_.id = "audio.to_clips";
    toSampler_.id = "audio.to_sampler";
    for (Button* b : {&half_, &twice_, &detect_, &reverse_, &normalise_, &toClips_, &toSampler_}) b->font = fonts::small;
    for (View* v : {static_cast<View*>(&gain_), static_cast<View*>(&pitch_), static_cast<View*>(&fine_), static_cast<View*>(&fadeIn_), static_cast<View*>(&fadeOut_), static_cast<View*>(&mode_), static_cast<View*>(&bpm_), static_cast<View*>(&half_), static_cast<View*>(&twice_),
                    static_cast<View*>(&detect_), static_cast<View*>(&reverse_), static_cast<View*>(&normalise_), static_cast<View*>(&slices_), static_cast<View*>(&by_), static_cast<View*>(&sensitivity_), static_cast<View*>(&toClips_), static_cast<View*>(&toSampler_)})
        addAndMakeVisible(v);
}

void AudioInspector::bind(ValueControl& control, const char* en, const char* zh, std::function<void(edit::ClipChanges&, double)> set) {
    control.onChange = [this, en, zh, set = std::move(set)](double v) {
        edit::ClipChanges changes;
        set(changes, v);
        model_.change(ui.tr(en, zh), changes);
    };
    control.onEnd = [this] { model_.gesture.end(); };
}

// -------------------------------------------------------------------------------------------- layout
void AudioInspector::resized() {
    labels_.clear();
    lines_.clear();
    const int left = kPad, right = getWidth() - kPad, width = right - left;
    const auto label = [&](Caption text, int x, int y, int w, int h, Align align = Align::left) { labels_.push_back({std::move(text), {static_cast<float>(x), static_cast<float>(y), static_cast<float>(w), static_cast<float>(h)}, align}); };
    const auto line = [&](int y) { lines_.push_back(static_cast<float>(y)); };

    // Three knobs, and the fades beside them.
    int y = 8;
    const int knob = 50;
    gain_.setBounds(left - 2, y, knob, 58);
    pitch_.setBounds(left - 2 + knob, y, knob, 58);
    fine_.setBounds(left - 2 + 2 * knob, y, knob, 58);
    const int column = left + 3 * knob + 6, wide = right - column;
    label({"In", "淡入"}, column, y + 3, 28, 22);
    fadeIn_.setBounds(column + 28, y + 3, wide - 28, 22);
    label({"Out", "淡出"}, column, y + 31, 28, 22);
    fadeOut_.setBounds(column + 28, y + 31, wide - 28, 22);
    y += 58 + 8;
    line(y);

    y += 8;
    mode_.setBounds(left, y, width, 26);
    y += 26 + kGap;
    label({"File BPM", "素材 BPM"}, left, y, 58, 24);
    int x = right;
    const auto fromRight = [&](Button& button, int w) {
        x -= w;
        button.setBounds(x, y, w, 24);
        x -= 4;
    };
    fromRight(detect_, 26);
    fromRight(twice_, 38);
    fromRight(half_, 38);
    bpm_.setBounds(left + 60, y, x - 2 - (left + 60), 24);
    y += 24 + kGap;
    reverse_.setBounds(left, y, (width - kGap) / 2, 26);
    normalise_.setBounds(left + (width + kGap) / 2, y, (width - kGap) / 2, 26);
    y += 26 + 8;
    line(y);

    y += 7;
    labels_.push_back({{"Slices", "切片"}, {static_cast<float>(left), static_cast<float>(y), 90.0f, 24.0f}, Align::left, true});
    slices_.setBounds(right - 34, y + 1, 34, 22);
    by_.setBounds(right - 34 - 8 - 84, y, 84, 24);
    y += 24 + kGap;
    label({"Sensitivity", "灵敏度"}, left, y, 62, 22);
    sensitivity_.setBounds(left + 62, y, width - 62, 22);
    y += 22 + kGap;
    toClips_.setBounds(left, y, (width - kGap) / 2, 26);
    toSampler_.setBounds(left + (width + kGap) / 2, y, (width - kGap) / 2, 26);
    y += 26 + 10;
    loudness_ = {static_cast<float>(left), static_cast<float>(y), static_cast<float>(width), 40.0f};
    requestFrame();
}

void AudioInspector::draw(Canvas& c) {
    const Theme& t = theme();
    for (const float y : lines_) c.rect({static_cast<float>(kPad), y, area().w - 2.0f * kPad, 1.0f}, t.lineSoft);
    for (const auto& l : labels_) {
        const bool off = l.text.en == "Sensitivity" && (!model_.showsCuts || model_.cutBy() != AudioModel::CutBy::transients);
        c.textIn(l.title ? fonts::strong : fonts::small, l.area, l.text.in(ui), l.title ? t.text : t.textDim.fade(off ? 0.45f : 1.0f), l.align);
    }
    // How many pieces there would be.
    if (slicesOn_ > 0.02f) {
        const auto pieces = static_cast<int>(model_.cuts().size()) + 1;
        const std::string text = !model_.knowsTransients() && model_.cutBy() == AudioModel::CutBy::transients ? std::string("...") : ui.chinese ? std::to_string(pieces) + " 片" : std::to_string(pieces);
        const float x = static_cast<float>(kPad) + c.measure(fonts::strong, ui.tr("Slices", "切片")) + 8.0f, w = c.measure(fonts::tiny, text) + 10.0f, y = static_cast<float>(slices_.getY());
        const gfx::ScopedAlpha on(c, slicesOn_);
        c.box({x, y + 3.0f, w, 15.0f}, t.accentSoft, 7.5f);
        c.text(fonts::tiny, x + w / 2.0f, y + 14.0f, text, t.accent, Align::center);
    }
    drawLoudness(c);
}

void AudioInspector::drawLoudness(Canvas& c) {
    const Theme& t = theme();
    const RectF r = loudness_;
    c.box(r, t.lcd, 5.0f);
    const auto level = model_.level();
    const Color ink = paint::lcdInk(t), dim = t.lcdDim;
    const auto cell = [&](RectF at, const char* title, double value, const char* unit, Color color) {
        c.text(fonts::tiny, at.x, at.y + 13.0f, title, dim);
        const std::string text = value <= kSilenceDb ? "-\xE2\x88\x9E" : edit::numberText(value, 1);
        const float w = c.text(fonts::title, at.x, at.y + 31.0f, level ? text : "--", color.fade(level ? 0.55f + 0.45f * measured_ : 0.4f));
        c.text(fonts::tiny, at.x + w + 4.0f, at.y + 31.0f, unit, dim);
    };
    const double peak = level ? level->truePeakDb : kSilenceDb;
    cell({r.x + 10.0f, r.y, r.w / 2.0f - 10.0f, r.h}, ui.tr("LOUDNESS", "响度"), level ? level->lufs : kSilenceDb, "LUFS", ink);
    cell({r.cx() + 8.0f, r.y, r.w / 2.0f - 10.0f, r.h}, ui.tr("TRUE PEAK", "真峰值"), peak, "dBTP", peak > 0.0 ? t.danger : peak > -1.0 ? t.warn : ink);
    c.rect({r.cx() - 0.5f, r.y + 8.0f, 1.0f, r.h - 16.0f}, dim.withAlpha(0.35f));
}

void AudioInspector::tick(double dt) {
    refresh();
    slicesOn_.set(model_.showsCuts ? 1.0f : 0.0f);
    measured_.set(model_.isMeasuring() ? 0.0f : 1.0f);
    for (Spring* s : {&slicesOn_, &measured_}) {
        if (ui.reducedMotion) s->snap(s->target());
        if (s->step(dt)) requestFrame();
    }
}

// -------------------------------------------------------------------------------------------- values
void AudioInspector::refresh() {
    const Clip* clip = model_.clip();
    if (clip == nullptr) return;
    const AudioContent& a = clip->audio;
    gain_.tint = pitch_.tint = fine_.tint = Tint::track(model_.color());
    gain_.setValue(a.gainDb);
    // While one of the pitch knobs passes the half between two semitones the other one stays where it is.
    if (std::abs(a.semitones - whole_) > 0.505) whole_ = std::round(a.semitones);
    pitch_.setValue(whole_);
    fine_.setValue(std::round((a.semitones - whole_) * 100.0));

    const double longest = std::max(1.0, (model_.tempo().ticksToSeconds(static_cast<double>(clip->end())) - model_.tempo().ticksToSeconds(static_cast<double>(clip->start))) * 1000.0);
    if (std::abs(longest - longest_) > 0.5) {
        longest_ = longest;
        ParamSpec in = fadeIn_.spec(), out = fadeOut_.spec();
        in.max = out.max = longest;
        fadeIn_.setSpec(std::move(in));
        fadeOut_.setSpec(std::move(out));
    }
    fadeIn_.setValue(fadeMs(true));
    fadeOut_.setValue(fadeMs(false));

    mode_.setIndex(static_cast<int>(a.stretch));
    const double known = a.bpm > 0.0 ? a.bpm : model_.media() != nullptr ? model_.media()->bpm : 0.0, found = model_.foundBpm();
    bpm_.setValue(known > 0.0 ? known : found > 0.0 ? found : 120.0);
    half_.setEnabled(a.bpm >= 20.0);
    twice_.setEnabled(a.bpm > 0.0 && a.bpm <= 499.0);
    detect_.setEnabled(found > 0.0 && std::abs(found - a.bpm) > 0.05);
    if (found != tipFor_) {
        tipFor_ = found;
        const std::string heard = edit::numberText(found, 2) + " BPM";
        detect_.setTip(found > 0.0 ? Caption{"Takes over the tempo that was heard: " + heard, "采用听出来的速度：" + heard} : Caption{"No steady beat was found in the recording", "没有听出稳定的节拍"});
    }
    reverse_.setOn(a.reversed);
    normalise_.setEnabled(model_.level().has_value() && model_.level()->truePeakDb > kSilenceDb);

    slices_.setOn(model_.showsCuts);
    by_.setIndex(static_cast<int>(model_.cutBy()));
    by_.setEnabled(model_.showsCuts);
    sensitivity_.setValue(model_.sensitivity() * 100.0);
    sensitivity_.setEnabled(model_.showsCuts && model_.cutBy() == AudioModel::CutBy::transients);
    const bool can = model_.showsCuts && !model_.cuts().empty();
    toClips_.setEnabled(can);
    toSampler_.setEnabled(can);
}

double AudioInspector::fadeMs(bool in) const {
    const Clip& c = *model_.clip();
    const TempoMap& tempo = model_.tempo();
    const auto at = [&](Tick t) { return tempo.ticksToSeconds(static_cast<double>(t)); };
    return 1000.0 * (in ? at(c.start + c.audio.fadeIn) - at(c.start) : at(c.end()) - at(c.end() - c.audio.fadeOut));
}

void AudioInspector::setFade(bool in, double ms) {
    const Clip& c = *model_.clip();
    const TempoMap& tempo = model_.tempo();
    const double seconds = ms / 1000.0;
    const double edge = tempo.ticksToSeconds(static_cast<double>(in ? c.start : c.end())), inner = tempo.secondsToTicks(edge + (in ? seconds : -seconds));
    const auto length = static_cast<Tick>(std::llround(std::abs(inner - static_cast<double>(in ? c.start : c.end()))));
    edit::ClipChanges changes;
    (in ? changes.fadeIn : changes.fadeOut) = length;
    model_.change(in ? ui.tr("Fade in", "淡入") : ui.tr("Fade out", "淡出"), changes);
}

void AudioInspector::setBpm(double bpm) {
    if (bpm <= 0.0) return;
    edit::ClipChanges changes;
    changes.bpm = std::clamp(bpm, 10.0, 999.0);
    model_.change(ui.tr("Tempo of the file", "素材速度"), changes);
}

void AudioInspector::setMode(StretchMode mode) {
    if (model_.clip() == nullptr) return;
    edit::ClipChanges changes;
    changes.stretch = mode;
    // Without a known tempo nothing is to change at first: the file is taken to be as fast as the song is here.
    const bool known = model_.clip()->audio.bpm > 0.0 || (model_.media() != nullptr && model_.media()->bpm > 0.0);
    if (mode != StretchMode::off && !known) changes.bpm = model_.foundBpm() > 0.0 ? model_.foundBpm() : std::clamp(model_.tempo().bpmAt(static_cast<double>(model_.clip()->start)), 10.0, 999.0);
    model_.changeNow(mode == StretchMode::off ? ui.tr("Own speed", "不跟随速度") : mode == StretchMode::repitch ? ui.tr("Follow tempo like a tape", "跟随速度（变调）") : ui.tr("Follow tempo", "跟随速度（不变调）"), changes);
}

void AudioInspector::changeGain(double by, const std::string& label) {
    if (model_.clip() == nullptr) return;
    edit::ClipChanges changes;
    changes.gainDb = std::round((std::max(-60.0, model_.clip()->audio.gainDb) + by) * 100.0) / 100.0;
    model_.changeNow(label, changes);
}

void AudioInspector::turnToPeak(double db) {
    if (const auto level = model_.level(); level && level->truePeakDb > kSilenceDb) changeGain(db - level->truePeakDb, ui.tr("Normalise clip", "归一化片段"));
}

void AudioInspector::turnToLoudness(double lufs) {
    if (const auto level = model_.level(); level && level->lufs > kSilenceDb) changeGain(lufs - level->lufs, ui.tr("Match loudness", "匹配响度"));
}

std::vector<MenuItem> AudioInspector::normaliseMenu() {
    std::vector<MenuItem> items;
    const juce::Component::SafePointer<AudioInspector> alive(this);
    for (const int db : {0, -1, -3, -6}) {
        items.push_back(item(std::string(ui.tr("Peak at ", "峰值到 ")) + std::to_string(db) + " dB", {}, [alive, db] { if (alive != nullptr) alive->turnToPeak(db); }));
        items.back().enabled = normalise_.isEnabled();
    }
    items.push_back(MenuItem::line());
    for (const int lufs : {-14, -16, -23}) {
        items.push_back(item(std::string(ui.tr("Loudness at ", "响度到 ")) + std::to_string(lufs) + " LUFS", {}, [alive, lufs] { if (alive != nullptr) alive->turnToLoudness(lufs); }));
        items.back().enabled = normalise_.isEnabled();
    }
    return items;
}

}  // namespace bitlody::ui::audioclip
