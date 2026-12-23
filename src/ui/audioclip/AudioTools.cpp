#include "ui/audioclip/AudioTools.h"

#include "ui/Overlay.h"
#include "ui/overlay/Shortcuts.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace bitlody::ui::audioclip {

AudioTools::AudioTools(UiContext& context, AudioModel& model)
    : View(context),
      model_(model),
      listen_(context, "headphones", {}, Button::Look::flat),
      clip_(context, {}),
      split_(context, "scissors", {}, Button::Look::flat),
      fit_(context, "arrows-out-line-horizontal", {}, Button::Look::flat),
      all_(context, "arrows-in-simple", {}, Button::Look::flat),
      zoom_(context, ParamSpec::linear("zoom", "Zoom", "缩放", 0.0, 1.0, 0.0)) {
    id = "audio.tools";
    listen_.id = "audio.listen";
    listen_.toggles = true;
    listen_.tint = &Theme::play;
    listen_.onToggle = [this](bool) { model_.toggleAudition(); };
    listen_.setTip({"Hear the clip alone\nor what is selected, without the effects of the track", "单独试听片段\n或选中的一段，不经过轨道效果"});
    clip_.id = "audio.clip";
    clip_.icon = "waveform";
    clip_.makeMenu = [this] { return clipItems(); };
    clip_.onMenu = [this](float x, float y) { if (model_.clip() != nullptr && ui.overlay != nullptr) ui.overlay->showContextMenu(clipMenu(ui, model_.clip()->id), clip_, x, y); };
    clip_.setTip({"Which clip of the track is shown\nRight-click: what can be done with it", "显示这条轨道的哪个片段\n右键：片段菜单"});
    split_.id = "audio.split";
    split_.onClick = [this] { if (onSplit) onSplit(); };
    fit_.id = "audio.zoom_clip";
    fit_.onClick = [this] { if (onZoomClip) onZoomClip(); };
    all_.id = "audio.zoom_all";
    all_.onClick = [this] { if (onZoomAll) onZoomAll(); };
    zoom_.id = "audio.zoom";
    zoom_.showsBubble = false;
    zoom_.setTip({"Zoom", "缩放"});
    zoom_.onChange = [this](double v) {
        // From everything to single samples, each step by the same factor. Around the middle, or the playhead.
        WaveAxis& axis = model_.axis;
        const double widest = (axis.high() - axis.low()) / axis.width(), closest = 1.0 / (28.0 * std::max(1.0, model_.picture.sampleRate()));
        const double scale = widest * std::pow(closest / widest, v);
        float x = axis.width() / 2.0f;
        if (const auto at = model_.playhead()) {
            const auto head = static_cast<float>((model_.time().placeAt(*at) - axis.targetStart()) / axis.targetScale());
            if (head > 0.0f && head < axis.width()) x = head;
        }
        axis.zoomBy(axis.targetScale() / std::max(1.0e-12, scale), x);
        requestFrame();
    };
    for (Button* b : {static_cast<Button*>(&listen_), static_cast<Button*>(&split_), static_cast<Button*>(&fit_), static_cast<Button*>(&all_)}) b->iconSize = 15.0f;
    for (View* v : {static_cast<View*>(&listen_), static_cast<View*>(&clip_), static_cast<View*>(&split_), static_cast<View*>(&fit_), static_cast<View*>(&all_), static_cast<View*>(&zoom_)}) addAndMakeVisible(v);
}

void AudioTools::resized() {
    // From the right: what matters least goes first when there is no room.
    struct Part { View* view; int width, rank; };
    const Part parts[] = {{&listen_, 28, 1}, {&clip_, 150, 0}, {&split_, 28, 3}, {&fit_, 28, 2}, {&all_, 28, 4}, {&zoom_, 96, 5}};
    constexpr int gap = 4;
    int worst = 5;
    const auto needed = [&](int rank) {
        int sum = 0;
        for (const auto& p : parts)
            if (p.rank <= rank) sum += p.width + gap;
        return sum;
    };
    while (worst > 0 && needed(worst) > getWidth() - 8) --worst;
    int x = std::max(0, getWidth() - needed(worst) - 4);
    for (const auto& p : parts) {
        p.view->setVisible(p.rank <= worst);
        if (p.rank > worst) continue;
        const int width = std::min(p.width, std::max(20, getWidth() - 8));
        p.view->setBounds(x, (getHeight() - 26) / 2, width, 26);
        x += width + gap;
    }
    requestFrame();
}

void AudioTools::refresh() {
    const Clip* clip = model_.clip();
    const std::string* name = clip != nullptr ? &clip->name : nullptr;
    if (name != nullptr && name->empty() && model_.media() != nullptr) name = &model_.media()->name;
    clip_.setText(name != nullptr ? Caption{*name} : Caption{"No clip", "没有片段"});
    clip_.iconTint = Tint::track(model_.color());
    const bool any = clip != nullptr;
    for (View* v : {static_cast<View*>(&listen_), static_cast<View*>(&split_), static_cast<View*>(&fit_), static_cast<View*>(&all_), static_cast<View*>(&zoom_)}) v->setEnabled(any);
    clip_.setEnabled(any || (model_.track() != nullptr && !model_.track()->clips.empty()));
    auto& keys = shortcuts(ui);
    split_.setTip({keys.tip("Split at the playhead", "edit.split"), keys.tip("在播放头切开", "edit.split")});
    fit_.setTip({keys.tip("Zoom to the clip and back", "view.zoom_selection"), keys.tip("放大到片段（再按还原）", "view.zoom_selection")});
    all_.setTip({keys.tip("Show the whole recording", "view.zoom_all"), keys.tip("看整个素材", "view.zoom_all")});
}

void AudioTools::tick(double) {
    listen_.setOn(model_.audition.isActive());
    const WaveAxis& axis = model_.axis;
    const double widest = (axis.high() - axis.low()) / std::max(1.0f, axis.width()), closest = 1.0 / (28.0 * std::max(1.0, model_.picture.sampleRate()));
    if (widest > closest) zoom_.setValue(std::clamp(std::log(axis.targetScale() / widest) / std::log(closest / widest), 0.0, 1.0));
}

std::vector<MenuItem> AudioTools::clipItems() {
    std::vector<MenuItem> items;
    if (model_.track() == nullptr) return items;
    const juce::Component::SafePointer<AudioTools> alive(this);
    for (const auto& c : model_.track()->clips) {
        if (c->type != ClipType::audio) continue;
        MenuItem entry = item(c->name.empty() ? c->id.str() : c->name, {}, [alive, id = c->id] { if (alive != nullptr) alive->model_.openClip(id); });
        entry.shortcut = model_.tempo().format(c->start);
        entry.checked = model_.clip() != nullptr && c->id == model_.clip()->id;
        items.push_back(std::move(entry));
    }
    return items;
}

}  // namespace bitlody::ui::audioclip
