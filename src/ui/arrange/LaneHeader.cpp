#include "ui/arrange/LaneHeader.h"

#include "api/ParamAccess.h"
#include "engine/Engine.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui::arrange {

LaneHeader::LaneHeader(UiContext& context, HeaderList& list, Stage& stage, const Row& row)
    : RowHeader(context, list, stage, row),
      on_(context, &Theme::accent, Caption("Automation on", "自动化生效")),
      param_(context, Caption(), {}, Button::Look::flat),
      hide_(context, "eye-slash", Caption("Hide this lane", "隐藏这一行"), Button::Look::flat),
      add_(context, "plus", Caption("Show another parameter", "再显示一个参数"), Button::Look::flat) {
    const std::string prefix = "arrange." + row.lane.str();
    id = prefix;
    on_.id = prefix + ".on";
    on_.radius = 3.0f;
    on_.onToggle = [this](bool on) {
        Json params = target();
        params["on"] = on;
        ui.run("automation_lane_set", std::move(params));
    };
    param_.id = prefix + ".param";
    param_.align = Align::left;
    param_.setTip(Caption("Choose the parameter", "选择参数"));
    param_.onClick = [this] { if (list_.onChooseParam) list_.onChooseParam(trackId(), laneId()); };
    hide_.id = prefix + ".hide";
    hide_.iconSize = 13.0f;
    hide_.onClick = [this] {
        const LaneId which = laneId();
        (void) ui.doc().edit(EditInfo(ui.tr("Hide automation", "隐藏自动化"), Actor::user(), {}, false), [which](Project& p) -> Result<void> {
            if (AutomationLane* l = p.editLane(which)) l->visible = false;
            return {};
        });
    };
    add_.id = prefix + ".add";
    add_.iconSize = 13.0f;
    add_.onClick = [this] { if (list_.onChooseParam) list_.onChooseParam(trackId(), LaneId()); };
    for (View* v : std::initializer_list<View*>{&on_, &param_, &hide_, &add_}) addAndMakeVisible(*v);
    layOut();
}

const AutomationLane* LaneHeader::lane() const noexcept { return stage_.index.song().findLane(row_.lane); }

Json LaneHeader::target() const {
    Json params = {{"track", row_.track.str()}};
    if (const AutomationLane* l = lane()) {
        params["param"] = l->target.param;
        if (l->target.device) params["device"] = l->target.device.str();
    }
    return params;
}

void LaneHeader::follow(const Row& row) {
    const bool moved = row.depth != row_.depth;
    RowHeader::follow(row);
    if (moved) layOut();
}

void LaneHeader::layOut() {
    const float h = std::max(1.0f, row_.full > 0.0f ? row_.full : row_.height), x = left() + 14.0f, right = size::headers - 6.0f;
    const bool two = h >= 40.0f;
    const float line = two ? std::min(17.0f, h / 2.0f - 6.0f) : h / 2.0f;
    const auto put = [](juce::Component& c, float px, float py, float w, float height) { c.setBounds(juce::roundToInt(px), juce::roundToInt(py), juce::roundToInt(w), juce::roundToInt(height)); };
    put(on_, x + 2.0f, line - 10.0f, 18.0f, 20.0f);
    put(hide_, right - 24.0f, line - 10.0f, 22.0f, 20.0f);
    put(add_, right - 47.0f, line - 10.0f, 22.0f, 20.0f);
    put(param_, x + 18.0f, line - 10.0f, right - 49.0f - x - 18.0f, 20.0f);
    const float second = line + 9.0f;
    detailArea_ = two ? RectF{x + 24.0f, second, 66.0f, 16.0f} : RectF{};
    valueArea_ = two ? RectF{x + 92.0f, second, right - 8.0f - x - 92.0f, 16.0f} : RectF{};
}

void LaneHeader::doubleClickedAt(float, float) {
    if (list_.onChooseParam) list_.onChooseParam(trackId(), laneId());
}

void LaneHeader::updateValue(const Track& track, const AutomationLane& lane, const LaneInfo& info) {
    const double tick = ui.engine().transport().tick;
    const std::uint64_t version = stage_.index.version();
    if (tick == shownAt_ && version == version_ && !value_.empty()) return;
    shownAt_ = tick;
    version_ = version;
    std::optional<double> v = lane.points.empty() ? std::nullopt : automatedValue(stage_.index.song(), track.id, lane.target, info.spec, tick);
    if (!v) v = paramInSong(ui.engine(), stage_.index.song(), track.id, lane.target, info.spec);
    value_ = v && info.known ? info.text(*v, ui.chinese) : std::string("–");
}

void LaneHeader::tick(double dt) {
    const AutomationLane* l = lane();
    const Track* t = stage_.index.track(row_.track);
    if (l == nullptr || t == nullptr) return;
    const LaneInfo& info = stage_.lanes.of(stage_.index, *t, *l);
    if (name_ != info.name) {
        name_ = info.name;
        param_.setText(Caption(name_));
    }
    if (detail_ != info.detail) {
        detail_ = info.detail;
        value_.clear();
    }
    on_.setOn(l->enabled);
    if (std::exchange(color_, t->color) != t->color) on_.setTint(Tint::track(t->color));      // asks for a frame every time
    updateValue(*t, *l, info);
    hover_.set(isHoveredWithin() ? 1.0f : 0.0f);
    if (ui.reducedMotion) hover_.snap(hover_.target());
    else if (hover_.step(dt)) requestFrame();
    // The buttons keep to the background until the pointer comes.
    hide_.opacity = add_.opacity = 0.35f + 0.65f * std::clamp(hover_.value(), 0.0f, 1.0f);
}

void LaneHeader::draw(Canvas& c) {
    const Track* t = stage_.index.track(row_.track);
    const AutomationLane* l = lane();
    if (t == nullptr || l == nullptr) return;
    const Theme& th = theme();
    drawRails(c);
    RectF b = box();
    b.h = std::max(4.0f, row_.height - 2.0f);
    b.x += 14.0f;
    b.w -= 14.0f;
    c.rect({left() + 2.0f, 0.0f, 2.0f, area().h}, th.track(t->color).base.withAlpha(0.7f));     // belongs to the track above
    c.box(b, th.panelHeader.mix(th.raised, 0.35f * std::clamp(hover_.value(), 0.0f, 1.0f)).withAlpha(0.75f), 5.0f);
    if (detailArea_.w > 0.0f) {
        c.textIn(gfx::fonts::small, detailArea_, detail_, th.textFaint);
        c.textIn(gfx::fonts::small, valueArea_, value_, l->enabled ? th.textDim : th.textFaint, Align::right);
    }
}

std::string LaneHeader::hintText() {
    return ui.tr("Automation of " + name_ + " " + value_ + " · Click the name for another parameter · Drag the lower edge for more room",
                 "自动化 " + name_ + " " + value_ + " · 点名字换参数 · 拖下边缘改高度");
}

}  // namespace bitlody::ui::arrange
