#include "ui/stepgrid/StepQuantize.h"

namespace bitlody::ui::stepgrid {

StepQuantize::StepQuantize(View& panel, StepModel& model)
    : View(panel.ui), panel_(&panel), model_(model), clip_(model.clip()->id), before_(model.clip()->midi), notes_(panel.ui.editor().notes), key_("steps.quantize." + clip_.str()),
      strength_(panel.ui, ParamSpec::percent("strength", "Strength", "强度", 100.0)), swing_(panel.ui, ParamSpec::percent("swing", "Swing", "摇摆", 0.0)) {
    id = "steps.quantize";
    setSize(184, 104);
    if (notes_.empty())
        for (const auto& n : before_->notes)
            if (model.layout().columnOf(n.start) >= 0) notes_.push_back(n.id);
    int x = 16;
    for (Knob* k : {&strength_, &swing_}) {
        k->setBounds(x, 34, 68, 62);
        x += 84;
        k->onChange = [this](double) { apply(); };
        addAndMakeVisible(k);
    }
    strength_.id = "steps.quantize.strength";
    swing_.id = "steps.quantize.swing";
    strength_.setTip({"How far the notes go to the grid", "音符向网格靠多近"});
    swing_.setTip({"How much every second step is late", "每隔一步推迟多少"});
    ui.doc().endGesture();
    apply();
}

StepQuantize::~StepQuantize() { ui.doc().endGesture(); }

void StepQuantize::apply() {
    if (panel_ == nullptr || model_.clip() == nullptr || model_.clip()->id != clip_ || notes_.empty()) return;
    edit::Quantize options;
    options.grid = model_.layout().step;
    options.origin = model_.layout().origin;
    options.strength = strength_.value() / 100.0;
    options.swing = swing_.value() / 100.0;
    model_.editMerged(ui.tr("Quantize", "量化"), key_, [&](MidiContent& m) {
        m = before_.get();
        return edit::quantizeNotes(m, notes_, options);
    });
}

void StepQuantize::draw(Canvas& c) {
    const std::string grid = std::string(ui.tr("Quantize to ", "量化到 ")) + model_.size().name;
    c.textIn(gfx::fonts::strong, {16.0f, 10.0f, area().w - 32.0f, 18.0f}, panel_ != nullptr ? grid : std::string(), theme().text);
}

}  // namespace bitlody::ui::stepgrid
