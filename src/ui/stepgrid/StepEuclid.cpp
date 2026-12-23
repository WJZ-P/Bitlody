#include "ui/stepgrid/StepEuclid.h"

#include "ui/controls/Paint.h"
#include "ui/stepgrid/StepLook.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace bitlody::ui::stepgrid {

namespace {

ParamSpec countSpec() { return ParamSpec::whole("hits", "Hits", "击数", 0, 32, 4).tip("How many steps of the figure play."); }
ParamSpec lengthSpec() { return ParamSpec::whole("length", "Steps", "步数", 2, 32, 16).tip("Length of the figure; it repeats up to the end of the pattern."); }
ParamSpec turnSpec() { return ParamSpec::whole("turn", "Turn", "旋转", 0, 31, 0).tip("Starts the figure this many steps further on."); }

}  // namespace

StepEuclid::StepEuclid(View& panel, StepModel& model, int row)
    : View(panel.ui), panel_(&panel), model_(model), clip_(model.clip()->id), pitch_(model.rows()[row].pitch), color_(model.rows()[row].color), name_(model.rows()[row].name),
      key_("steps.euclid." + clip_.str() + "." + std::to_string(pitch_)), count_(panel.ui, countSpec()), length_(panel.ui, lengthSpec()), turn_(panel.ui, turnSpec()) {
    id = "steps.euclid";
    setSize(288, 128);
    figure_.length = std::clamp(model.columnsPerBar(), 2, 32);
    // Begins with as many hits as the row has in its first figure.
    int lit = 0;
    for (const auto& s : model.table().row(row)) lit += s.column < figure_.length ? 1 : 0;
    figure_.hits = lit > 0 ? lit : 4;
    int x = 130;
    for (Knob* k : {&count_, &length_, &turn_}) {
        k->tint = Tint::track(color_);
        k->setBounds(x, 48, 48, 62);
        x += 50;
        addAndMakeVisible(k);
    }
    count_.id = "steps.euclid.hits";
    length_.id = "steps.euclid.length";
    turn_.id = "steps.euclid.turn";
    count_.setValue(figure_.hits);
    length_.setValue(figure_.length);
    count_.onChange = [this](double v) { figure_.hits = static_cast<int>(std::lround(v)); apply(); };
    length_.onChange = [this](double v) { figure_.length = static_cast<int>(std::lround(v)); apply(); };
    turn_.onChange = [this](double v) { figure_.rotation = static_cast<int>(std::lround(v)); apply(); };
    ui.doc().endGesture();
    apply();
}

StepEuclid::~StepEuclid() { ui.doc().endGesture(); }

void StepEuclid::apply() {
    hits_ = steps::figureOf(figure_);
    requestFrame();
    if (!isAlive()) return;
    const int row = model_.rows().find(pitch_);
    const auto options = model_.newStep(std::max(0, row));
    const StepLayout layout = model_.layout();
    model_.editMerged(ui.tr("Euclidean rhythm", "欧几里得节奏"), key_, [&](MidiContent& m) { return steps::euclid(m, layout, pitch_, figure_, options); });
}

void StepEuclid::tick(double dt) {
    lit_.resize(hits_.size(), Spring(0.0f, 0.12f));
    for (std::size_t i = 0; i < lit_.size(); ++i) {
        lit_[i].set(hits_[i] ? 1.0f : 0.0f);
        if (lit_[i].step(dt)) requestFrame();
    }
    if (isAlive() && model_.playing()) requestFrame();
}

void StepEuclid::draw(Canvas& c) {
    const Theme& t = theme();
    const Color own = t.track(color_).base;
    c.textIn(gfx::fonts::strong, {130.0f, 8.0f, area().w - 138.0f, 18.0f}, name_, t.text);
    c.textIn(gfx::fonts::small, {130.0f, 25.0f, area().w - 138.0f, 16.0f}, std::to_string(std::min(figure_.hits, figure_.length)) + " / " + std::to_string(figure_.length) + ui.tr(" Euclidean", " 欧几里得"), t.textFaint);

    const float cx = 64.0f, cy = area().h / 2.0f, radius = 46.0f;
    c.ring(cx, cy, radius, 1.5f, 0.0f, 360.0f, t.lineSoft);
    const auto playing = isAlive() ? model_.playing() : std::nullopt;
    const int now = playing && figure_.length > 0 ? static_cast<int>(*playing) % figure_.length : -1;
    const float dot = std::clamp(2.0f * 3.14159f * radius / static_cast<float>(std::max<std::size_t>(1, hits_.size())) * 0.36f, 2.6f, 6.5f);
    const auto place = [&](std::size_t i) {
        const double angle = 2.0 * std::numbers::pi * static_cast<double>(i) / static_cast<double>(hits_.size());
        return gfx::Point{cx + radius * static_cast<float>(std::sin(angle)), cy - radius * static_cast<float>(std::cos(angle))};
    };
    // Lines from hit to hit show the shape of the rhythm.
    std::size_t first = hits_.size(), last = hits_.size();
    for (std::size_t i = 0; i < hits_.size(); ++i) {
        if (!hits_[i]) continue;
        if (first == hits_.size()) first = i;
        if (last != hits_.size()) c.line(place(last).x, place(last).y, place(i).x, place(i).y, own.withAlpha(0.35f), 1.5f);
        last = i;
    }
    if (first != last) c.line(place(last).x, place(last).y, place(first).x, place(first).y, own.withAlpha(0.35f), 1.5f);
    for (std::size_t i = 0; i < hits_.size(); ++i) {
        const auto p = place(i);
        const float on = i < lit_.size() ? lit_[i].value() : 0.0f, lamp = static_cast<int>(i) == now ? 1.0f : 0.0f;
        if (lamp > 0.0f) c.glow({p.x - dot, p.y - dot, 2.0f * dot, 2.0f * dot}, dot, 7.0f, (on > 0.5f ? own : t.play).withAlpha(0.8f * t.glow));
        c.circle(p.x, p.y, dot * (0.72f + 0.28f * on), steplook::dark(t, false).mix(own, on).lighter(0.4f * lamp), t.line.fade(1.0f - on));
    }
}

}  // namespace bitlody::ui::stepgrid
