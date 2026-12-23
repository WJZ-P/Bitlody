#include "ui/mixer/MixerTools.h"

#include "ui/mixer/MixerPanel.h"

#include <algorithm>
#include <array>
#include <initializer_list>

namespace bitlody::ui::mixer {

MixerTools::MixerTools(UiContext& context, MixerPanel& mixer)
    : View(context), mixer_(mixer), mute_(context, "M", &Theme::mute, {"Unmute all tracks", "取消所有静音"}), solo_(context, "S", &Theme::solo, {"End all solos", "取消所有独奏"}),
      peaks_(context, "arrow-counter-clockwise", {"Reset all peaks", "清除所有峰值"}, Button::Look::flat), devices_(context, "stack", {"Devices", "设备"}, Button::Look::flat),
      sends_(context, "arrow-elbow-down-right", {"Sends", "发送"}, Button::Look::flat), pan_(context, "arrows-left-right", {"Pan", "声像"}, Button::Look::flat),
      analysis_(context, "gauge", {"Spectrum and loudness", "频谱和响度"}, Button::Look::flat),
      width_(context, {{{"Width: auto", "宽度：自动"}}, {{"Narrow", "窄"}}, {{"Normal", "标准"}}, {{"Wide", "宽"}}}) {
    mute_.id = "mixer.tools.unmute";
    solo_.id = "mixer.tools.unsolo";
    peaks_.id = "mixer.tools.peaks";
    devices_.id = "mixer.tools.devices";
    sends_.id = "mixer.tools.sends";
    pan_.id = "mixer.tools.pan";
    analysis_.id = "mixer.tools.analysis";
    width_.id = "mixer.tools.width";
    mute_.onToggle = [this](bool) { ui.run("track_unmute_all"); showState(); };
    solo_.onToggle = [this](bool) { ui.run("track_unsolo_all"); showState(); };
    peaks_.onClick = [this] { mixer_.resetAllPeaks(); };
    const auto part = [this](IconButton& b, bool Parts::* which) {
        b.toggles = true;
        b.onToggle = [this, which](bool on) {
            Parts p = mixer_.parts();
            p.*which = on;
            mixer_.setParts(p);
        };
    };
    part(devices_, &Parts::devices);
    part(sends_, &Parts::sends);
    part(pan_, &Parts::pan);
    analysis_.toggles = true;
    analysis_.onToggle = [this](bool on) { mixer_.setAnalysis(on); };
    width_.flat = true;
    width_.onChange = [this](int index) { mixer_.setWidth(static_cast<MixerPanel::Width>(index)); };
    for (View* v : std::initializer_list<View*>{&width_, &devices_, &sends_, &pan_, &analysis_, &peaks_, &mute_, &solo_}) addAndMakeVisible(*v);
}

void MixerTools::showState() {
    mute_.setOn(mixer_.anyMuted());
    solo_.setOn(mixer_.anySoloed());
    devices_.setOn(mixer_.parts().devices);
    sends_.setOn(mixer_.parts().sends);
    pan_.setOn(mixer_.parts().pan);
    analysis_.setOn(mixer_.showsAnalysis());
    width_.setIndex(static_cast<int>(mixer_.width()));
}

void MixerTools::tick(double) { showState(); }

void MixerTools::resized() {
    // From the right; what has no room is left out, the least important first.
    struct Part { View* view; int width, gap, rank; };
    const std::array<Part, 8> all{{{&solo_, 22, 3, 1}, {&mute_, 22, 9, 1}, {&peaks_, 24, 9, 2}, {&analysis_, 24, 2, 4}, {&pan_, 24, 2, 4}, {&sends_, 24, 2, 4}, {&devices_, 24, 9, 4}, {&width_, 96, 0, 3}}};
    int most = 5;
    const auto needed = [&] {
        int sum = 8;
        for (const Part& p : all)
            if (p.rank < most) sum += p.width + p.gap;
        return sum;
    };
    while (most > 1 && needed() > getWidth()) --most;
    lines_.clear();
    int x = getWidth() - 8;
    for (const Part& p : all) {
        p.view->setVisible(p.rank < most);
        if (p.rank >= most) continue;
        x -= p.width;
        p.view->setBounds(x, (getHeight() - 24) / 2, p.width, 24);
        x -= p.gap;
        if (p.gap >= 9) lines_.push_back(static_cast<float>(x) + 4.0f);
    }
}

void MixerTools::draw(Canvas& c) {
    for (const float x : lines_) c.rect({x, area().cy() - 7.0f, 1.0f, 14.0f}, theme().lineSoft);
}

}  // namespace bitlody::ui::mixer
