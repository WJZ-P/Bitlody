// Compressor, limiter, gate, transient shaper and ducker: their curves, and what they did during the last seconds.
#include "core/Model.h"
#include "devices/effects/CompressorCurve.h"
#include "devices/effects/EffectCurves.h"
#include "ui/Overlay.h"
#include "ui/controls/Choice.h"
#include "ui/controls/Displays.h"
#include "ui/devices/bodies/Bodies.h"
#include "ui/devices/bodies/Common.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::bodies {

namespace {

namespace fonts = gfx::fonts;

// The track that triggers a compressor or a gate instead of its own signal.
class SidechainCell final : public View {
public:
    explicit SidechainCell(DeviceLink& link) : View(link.ui), link_(link), list_(link.ui, {}, -1) {
        setInterceptsMouseClicks(false, true);
        list_.id = "device." + link.id.str() + ".sidechain";
        list_.icon = "arrows-merge";
        list_.setTip({"Side-chain\nThe track that triggers this device, e.g. the kick", "侧链\n由哪条轨道触发，例如底鼓"});
        list_.makeMenu = [this] { return menu(); };
        addAndMakeVisible(list_);
        read();
    }
    void resized() override { list_.setBounds(2, juce::roundToInt(cell::centre(area().h)) - 11, getWidth() - 4, 22); }
    void tick(double) override {
        if (std::exchange(seen_, ui.doc().revision()) != ui.doc().revision() || chinese_ != ui.chinese) read();       // tracks can be renamed
    }
    void draw(Canvas& c) override { c.text(fonts::tiny, area().cx(), cell::labelTop(area().h) + 9.5f, ui.tr("Triggered by", "触发来源"), theme().textDim, Align::center); }

private:
    TrackId source() const {
        const Json& state = link_.state();
        if (!state.is_object()) return {};
        const auto it = state.find("sidechain");
        return it != state.end() && it->is_string() ? TrackId::parse(it->get<std::string>()).value_or(TrackId{}) : TrackId{};
    }
    void read() {
        chinese_ = ui.chinese;
        const Track* from = ui.project().findTrack(source());
        list_.setText(from != nullptr ? Caption{from->name, from->name} : Caption{"Its own signal", "自身信号"});
        list_.iconTint = from != nullptr ? link_.tint : Tint(&Theme::textFaint);
    }
    std::vector<MenuItem> menu() {
        UiContext* context = &ui;
        const auto choose = [context, device = link_.id.str()](std::string track) { return [context, device, track = std::move(track)] { context->run("device_set", {{"device", device}, {"sidechain", track}}); }; };
        const TrackId now = source();
        std::vector<MenuItem> items;
        items.push_back(item(ui.tr("Its own signal", "自身信号"), {}, choose("none")));
        items.back().checked = !now;
        items.push_back(MenuItem::line());
        for (const auto& t : ui.project().tracks) {
            if (t->id == link_.track) continue;
            items.push_back(item(t->name, {}, choose(t->id.str())));
            items.back().swatch = theme().track(t->color).base;
            items.back().checked = t->id == now;
        }
        return items;
    }

    DeviceLink& link_;
    Dropdown list_;
    std::uint64_t seen_ = 0;
    bool chinese_ = false;
};

// ------------------------------------------------------------------------------------------ curve
// Level in against level out, with a dot where the sound is right now.
class CompressorPicture final : public HandlePicture {
public:
    explicit CompressorPicture(DeviceLink& link)
        : HandlePicture(link), threshold_(link.param("threshold")), ratio_(link.param("ratio")), knee_(link.param("knee")), makeup_(link.param("makeup")), autoMakeup_(link.param("auto_makeup")), mix_(link.param("mix")) {
        setTip({"Curve\nLevel in from left to right, level out upwards. Drag the threshold sideways and the end up and down", "压缩曲线\n横轴是输入电平，纵轴是输出电平。左右拖阈值，上下拖右端改变压缩比"});
    }

protected:
    void drawPicture(Canvas& c, RectF plot) override {
        const Theme& t = theme();
        if (isStale()) sample(line_, plot, [this](float x) { return place(out(kBottom + x * (kTop - kBottom), ratio_.shown())); });
        for (float db = kBottom + 12.0f; db <= kTop; db += 12.0f) {
            const float at = place(db);
            c.rect({plot.x + plot.w * at, plot.y, c.hairline(), plot.h}, t.gridBeat.fade(db == 0.0f ? 1.0f : 0.45f));
            c.rect({plot.x, plot.bottom() - plot.h * at, plot.w, c.hairline()}, t.gridBeat.fade(db == 0.0f ? 1.0f : 0.45f));
        }
        c.line(plot.x, plot.bottom(), plot.right(), plot.y, t.gridBeat, 1.0f);
        const float x = plot.x + plot.w * place(threshold_.shown()), y = plot.bottom() - plot.h * place(out(threshold_.shown(), ratio_.shown()));
        c.rect({x, y, c.hairline(), plot.bottom() - y}, t.accent.withAlpha(0.45f));
        drawCurve(c, plot, line_, ink(), 0.0f, 0.24f);
        if (link_.isActive()) {
            const float in = link_.visual(0);
            if (in > kBottom) drawDot(c, plot.x + plot.w * std::min(1.0f, place(in)), plot.bottom() - plot.h * std::clamp(place(in + link_.visual(1)), 0.0f, 1.0f), ink(), 3.4f);
        }
        drawHandles(c, plot);
    }
    void layHandles(std::vector<Handle>& all) override {
        all.push_back({place(threshold_.shown()), std::clamp(place(out(threshold_.shown(), ratio_.shown())), 0.0f, 1.0f), {threshold_}});
        all.push_back({place(0.0), std::clamp(place(out(0.0, ratio_.shown())), 0.0f, 1.0f), {ratio_}});
    }
    void moveHandle(int handle, float x, float y) override {
        if (handle == 0) {
            link_.change({{threshold_, kBottom + x * (kTop - kBottom)}});
            return;
        }
        // The ratio that brings the end of the curve to the pointer. Makeup and mix move it as well, so it is searched.
        const double wanted = kBottom + y * (kTop - kBottom);
        double low = 0.0, high = 1.0;
        for (int i = 0; i < 24; ++i) {
            const double middle = 0.5 * (low + high);
            (out(0.0, ratio_.spec().fromNormal(middle)) > wanted ? low : high) = middle;
        }
        link_.change({{ratio_, ratio_.spec().fromNormal(0.5 * (low + high))}});
    }
    RectF plotArea() const override { return area().inset(6.0f, 6.0f); }

private:
    static constexpr float kBottom = -60.0f, kTop = 6.0f;
    static float place(double db) noexcept { return static_cast<float>((db - kBottom) / (kTop - kBottom)); }
    double out(double in, double ratio) const noexcept {
        const CompressorCurve curve{threshold_.shown(), ratio, knee_.shown()};
        const double gain = makeup_.shown() + (autoMakeup_.on() ? compressorAutoMakeupDb(curve) : 0.0) - compressorReductionDb(curve, in), mix = mix_.shown() / 100.0;
        return in + 20.0 * std::log10(1.0 - mix + mix * std::pow(10.0, gain / 20.0));
    }
    const Param threshold_, ratio_, knee_, makeup_, autoMakeup_, mix_;
    Line line_;
};

// ---------------------------------------------------------------------------------------- transient
// A drum hit as it was and as it becomes.
class TransientPicture final : public HandlePicture {
public:
    explicit TransientPicture(DeviceLink& link) : HandlePicture(link), attack_(link.param("attack")), sustain_(link.param("sustain")), attackTime_(link.param("attack_time")), sustainTime_(link.param("sustain_time")) {
        setTip({"Shape of a hit\nDrag the dots: up and down how much, sideways how long", "击打的形状\n拖动圆点：上下是多少，左右是多长"});
    }

protected:
    void drawPicture(Canvas& c, RectF plot) override {
        if (isStale()) {
            sample(before_, plot, [](float x) { return level(hit(x)); }, 1.0f);
            sample(after_, plot, [this](float x) { return level(hit(x) + gain(x)); }, 1.0f);
        }
        drawGrid(c, plot, 4, 3);
        c.polyline(before_, theme().textFaint.withAlpha(0.8f), 1.2f);
        drawCurve(c, plot, after_, ink(), 0.0f, 0.30f);
        if (link_.isActive() && std::abs(link_.visual(0)) > 0.05f) {
            // How much is added or taken away right now.
            const float high = std::clamp(link_.visual(0) / 24.0f, -1.0f, 1.0f) * plot.h * 0.5f, x = plot.right() - 5.0f;
            c.box({x, high > 0.0f ? plot.cy() - high : plot.cy(), 4.0f, std::max(1.5f, std::abs(high))}, high > 0.0f ? ink() : theme().warn, 1.5f);
        }
        drawHandles(c, plot);
    }
    void layHandles(std::vector<Handle>& all) override {
        const float hitEnd = kStart + kAttack * attackTime_.place(), tailEnd = kTail + kSustain * sustainTime_.place();
        all.push_back({hitEnd, level(hit(hitEnd) + gain(hitEnd)), {attack_, attackTime_}, {"Attack", "起音"}});
        all.push_back({tailEnd, level(hit(tailEnd) + gain(tailEnd)), {sustain_, sustainTime_}, {"Sustain", "延音"}});
    }
    void moveHandle(int handle, float x, float y) override {
        const auto place = [](float at, float from, float room) { return std::clamp((at - from) / room, 0.0f, 1.0f); };
        const float time = handle == 0 ? place(x, kStart, kAttack) : place(x, kTail, kSustain), at = handle == 0 ? kStart + kAttack * time : kTail + kSustain * time;
        // The dot sits on the curve, so its height says how much louder the hit is there than before.
        double amount = static_cast<double>((y * kRange - kFloor - hit(at)) / (handle == 0 ? kHitGain : kTailGain)) * 100.0;
        if (std::abs(amount) < 5.0) amount = 0.0;
        if (handle == 0) link_.change({{attack_, amount}, {attackTime_, attackTime_.spec().fromNormal(time)}}, ui.tr("Attack", "起音"));
        else link_.change({{sustain_, amount}, {sustainTime_, sustainTime_.spec().fromNormal(time)}}, ui.tr("Sustain", "延音"));
    }

private:
    static constexpr float kFront = 0.03f, kStart = 0.07f, kAttack = 0.20f, kTail = 0.50f, kSustain = 0.42f;        // where things are, 0..1
    static constexpr float kFloor = 42.0f, kRange = 52.0f, kHitGain = 14.0f, kTailGain = 16.0f;                     // dB
    static float hit(float x) noexcept { return x < kFront ? -kFloor - 6.0f : -6.0f - 30.0f * (x - kFront); }       // dB of a decaying drum
    static float level(float db) noexcept { return std::clamp((db + kFloor) / kRange, 0.0f, 1.0f); }
    // Up to the first dot the hit is changed, from the second one on the tail; in between it goes over.
    float gain(float x) const noexcept {
        if (x < kFront) return 0.0f;
        const float hitEnd = kStart + kAttack * attackTime_.place(), tailEnd = kTail + kSustain * sustainTime_.place();
        const float after = std::max(0.0f, x - hitEnd) / 0.07f, late = std::clamp((x - hitEnd) / (tailEnd - hitEnd), 0.0f, 1.0f);
        return static_cast<float>(attack_.shown() / 100.0) * kHitGain * std::exp(-after * after) + static_cast<float>(sustain_.shown() / 100.0) * kTailGain * late * late * (3.0f - 2.0f * late);
    }
    const Param attack_, sustain_, attackTime_, sustainTime_;
    Line before_, after_;
};

// ------------------------------------------------------------------------------------------- ducker
// The volume during one cycle, beat by beat, with a dot that runs along.
class DuckerPicture final : public HandlePicture {
public:
    explicit DuckerPicture(DeviceLink& link)
        : HandlePicture(link), depth_(link.param("depth")), attack_(link.param("attack")), hold_(link.param("hold")), release_(link.param("release")), curve_(link.param("curve")), offset_(link.param("offset")) {
        setTip({"Volume during one cycle\nDrag the dots: depth, hold and release", "一个周期内的音量\n拖动圆点调整深度、保持和恢复"});
    }

protected:
    void drawPicture(Canvas& c, RectF plot) override {
        const Theme& t = theme();
        if (isStale()) sample(line_, plot, [this](float x) { return volume(static_cast<double>(x) * 0.9999); }, 1.0f);
        drawGrid(c, plot, 4, 2);
        drawCurve(c, plot, line_, ink(), 0.0f, 0.30f, 2.0f);
        // What is taken away.
        for (std::size_t i = 1; i < line_.size(); ++i) c.trapezoid(line_[i - 1].x, line_[i].x - line_[i - 1].x, plot.y, plot.y, line_[i - 1].y, line_[i].y, t.warn.withAlpha(0.07f));
        if (link_.isActive()) {
            const float x = link_.visual(0) + static_cast<float>(offset_.shown() / 100.0), phase = x - std::floor(x);          // where it is in time, not in the curve
            c.rect({plot.x + plot.w * phase, plot.y, c.hairline(), plot.h}, t.text.withAlpha(0.25f));
            drawDot(c, plot.x + plot.w * phase, plot.bottom() - plot.h * std::clamp(link_.visual(1), 0.0f, 1.0f), ink(), 3.6f);
        }
        drawHandles(c, plot);
    }
    void layHandles(std::vector<Handle>& all) override {
        const double start = (offset_.shown() + attack_.shown() + hold_.shown()) / 100.0, end = start + release_.shown() / 100.0, low = 1.0 - depth_.shown() / 100.0;
        all.push_back({wrapped(start), static_cast<float>(low), {depth_, hold_}, {"Depth and hold", "深度与保持"}});
        all.push_back({end >= 0.999 && end <= 1.001 ? 1.0f : wrapped(end), 1.0f, {release_}});
    }
    void moveHandle(int handle, float x, float y) override {
        const double at = static_cast<double>(x) * 100.0 - offset_.value() - attack_.value();
        if (handle == 0) link_.change({{depth_, (1.0 - y) * 100.0}, {hold_, at < -50.0 ? at + 100.0 : at}}, ui.tr("Depth and hold", "深度与保持"));
        else link_.change({{release_, at - hold_.value() <= 0.0 ? at - hold_.value() + 100.0 : at - hold_.value()}});
    }

private:
    static float wrapped(double x) noexcept { return static_cast<float>(x - std::floor(x)); }
    float volume(double x) const noexcept {
        const double p = x - offset_.shown() / 100.0;
        return static_cast<float>(1.0 - depth_.shown() / 100.0 * duckerAmount({attack_.shown() / 100.0, hold_.shown() / 100.0, release_.shown() / 100.0, curve_.shown() / 100.0}, p - std::floor(p)));
    }
    const Param depth_, attack_, hold_, release_, curve_, offset_;
    Line line_;
};

// --------------------------------------------------------------------------------- what triggers it
// The part of the sound that the detector listens to: everything between the two cuts.
class KeyPicture final : public HandlePicture {
public:
    explicit KeyPicture(DeviceLink& link) : HandlePicture(link), low_(link.param("sc_low_cut")), high_(link.param("sc_high_cut")) {
        setTip({"What triggers it\nOnly this part of the sound is measured. Drag the dots", "触发的频段\n只有这一段声音会被检测，拖动圆点调整"});
    }

protected:
    void drawPicture(Canvas& c, RectF plot) override {
        if (isStale()) sample(line_, plot, [this](float x) { return place(response(SpectrumDisplay::hzAt(x))); });
        drawHzGrid(c, theme(), plot, plot.w > 110.0f);
        drawCurve(c, plot, line_, ink(), 0.0f, 0.24f, 1.6f);
        drawHandles(c, plot);
    }
    void layHandles(std::vector<Handle>& all) override {
        for (const Param* p : {&low_, &high_})
            if (p->exists()) all.push_back({SpectrumDisplay::placeOf(p->shown()), place(response(p->shown())), {*p}});
    }
    void moveHandle(int handle, float x, float) override {
        const Param& p = handle == 0 ? low_ : high_;
        link_.change({{p, SpectrumDisplay::hzAt(x)}});
    }
    RectF plotArea() const override { return area().inset(1.0f, 2.0f); }

private:
    static float place(double db) noexcept { return std::clamp(static_cast<float>((db + 30.0) / 42.0), -0.15f, 1.0f); }
    double response(double hz) const noexcept {             // two filters with 12 dB per octave; at the end of their range they are off
        const auto cut = [](double ratio) { return -10.0 * std::log10(1.0 + ratio * ratio * ratio * ratio); };
        double db = low_.shown() > 20.5 ? cut(low_.shown() / hz) : 0.0;
        if (high_.exists() && high_.shown() < 19900.0) db += cut(hz / high_.shown());
        return db;
    }
    const Param low_, high_;
    Line line_;
};

void sidechain(DeviceLink& link, DeviceBody& body, std::vector<const char*> knobs) {
    auto& s = body.section({"Side-chain", "侧链"}, 6);
    s.picture(std::make_unique<KeyPicture>(link), {40.0f, 110.0f, 130.0f});
    s.add<SidechainCell>(6, link);
    for (const char* p : knobs) s.knob(p);
    s.toggle("sc_listen", {"Listen", "监听"});
}

}  // namespace

// ------------------------------------------------------------------------------------------- bodies
Body compressor(DeviceLink& link) {
    DeviceLink* l = &link;
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"Compression", "压缩"}, 12);
    LevelPicture::Look look;
    look.level = [l] { return l->visual(0); };
    look.reduction = [l] { return l->visuals() != nullptr ? l->visuals()->reductionDb.load(std::memory_order_relaxed) : 0.0f; };
    auto history = std::make_unique<LevelPicture>(link, std::move(look));
    history->line(link.param("threshold"));
    history->setTip({"The last seconds\nLevel from below, how far it is turned down from above", "最近几秒\n下方是电平，上方是压缩量"});
    s.picture(std::make_unique<PicturePair>(link.ui, std::make_unique<CompressorPicture>(link), std::move(history)), {90.0f, 156.0f, 260.0f});
    for (const char* p : {"threshold", "ratio", "knee", "attack", "release", "makeup"}) s.knob(p);
    s.toggle("auto_makeup", {"Auto gain", "自动补偿"});
    s.knob("mix");
    s.knob("lookahead");
    s.add<ParamSegments>(4, link, link.param("detector"));
    sidechain(link, *body, {"sc_low_cut"});
    return body;
}

Body limiter(DeviceLink& link) {
    DeviceLink* l = &link;
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"Limiter", "限幅"}, 10);
    LevelPicture::Look look;
    look.bottom = -36.0f;
    look.top = 12.0f;
    look.level = [l] { return l->visual(0); };
    look.second = [l] { return l->visual(1); };
    look.reduction = [l] { return l->visuals() != nullptr ? l->visuals()->reductionDb.load(std::memory_order_relaxed) : 0.0f; };
    auto history = std::make_unique<LevelPicture>(link, std::move(look));
    history->line(link.param("ceiling"));
    history->setTip({"The last seconds\nDim: what comes in. Bright: what goes out. From above: how far it is turned down", "最近几秒\n暗色是输入，亮色是输出，上方是压低的量"});
    s.picture(std::move(history), {90.0f, 180.0f, 240.0f});
    for (const char* p : {"gain", "ceiling", "release"}) s.knob(p);
    s.toggle("auto_release", {"Auto", "自动"});
    s.toggle("true_peak");
    return body;
}

Body gate(DeviceLink& link) {
    DeviceLink* l = &link;
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"Gate", "噪声门"}, 12);
    LevelPicture::Look look;
    look.bottom = -80.0f;
    look.level = [l] { return l->visual(0); };
    look.open = [l] { return l->visual(1) > 0.5f; };
    auto history = std::make_unique<LevelPicture>(link, std::move(look));
    history->line(link.param("threshold"));
    history->lineBelow(link.param("hysteresis"));
    history->setTip({"The last seconds\nBright where the gate was open. It opens above the upper line and closes below the lower one", "最近几秒\n亮的地方门是打开的：高于上线打开，低于下线关闭"});
    s.picture(std::move(history), {90.0f, 176.0f, 260.0f});
    for (const char* p : {"threshold", "hysteresis", "attack", "hold", "release", "range"}) s.knob(p);
    sidechain(link, *body, {"sc_low_cut", "sc_high_cut"});
    return body;
}

Body transient(DeviceLink& link) {
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"Shape", "塑形"}, 10);
    s.picture(std::make_unique<TransientPicture>(link), {90.0f, 180.0f, 240.0f});
    s.knob("attack");
    s.knob("attack_time", {"Hit length", "起音时长"});
    s.knob("sustain");
    s.knob("sustain_time", {"Tail length", "延音时长"});
    s.knob("output");
    return body;
}

Body ducker(DeviceLink& link) {
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"Pumping", "泵感"}, 15);
    s.picture(std::make_unique<DuckerPicture>(link), {90.0f, 180.0f, 280.0f});
    s.choice("rate", 3);
    for (const char* p : {"depth", "attack", "hold", "release", "curve", "offset"}) s.knob(p);
    return body;
}

}  // namespace bitlody::ui::bodies
