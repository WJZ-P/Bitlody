#include "ui/devices/DeviceBody.h"

#include "ui/devices/bodies/Bodies.h"

#include <algorithm>
#include <cstddef>
#include <string_view>
#include <utility>

namespace bitlody::ui {

DeviceBody::DeviceBody(DeviceLink& link) : View(link.ui), link_(link) { setInterceptsMouseClicks(false, true); }

Section& DeviceBody::section(Caption title, int columns) {
    sections_.push_back(std::make_unique<Section>(link_, std::move(title), columns));
    addAndMakeVisible(*sections_.back());
    return *sections_.back();
}

Section& DeviceBody::alternative(Section& leader, Caption title, int columns) {
    auto& s = section(std::move(title), columns);
    alternatives_.emplace_back(&s, &leader);
    s.setVisible(false);
    return s;
}

std::vector<DeviceBody::Column> DeviceBody::columnsFor(float height) const {
    std::vector<Column> columns;
    for (const auto& s : sections_) {
        if (std::any_of(alternatives_.begin(), alternatives_.end(), [&](const auto& a) { return a.first == s.get(); })) continue;
        const auto fit = s->fit(height);
        if (!columns.empty() && s->stacks) {
            // Below the section before it, when both fit and hardly any width is lost.
            auto& last = columns.back();
            const float width = std::max(last.width, fit.width), least = s->fitWidth(width).least;
            float above = 0.0f;
            for (const Section* other : last.sections) above += other->fitWidth(width).least + kGap;
            if (above + least <= height + 0.5f && fit.width > 0.55f * last.width && last.width > 0.55f * fit.width) {
                last.sections.push_back(s.get());
                last.width = width;
                last.least = above + least;
                continue;
            }
        }
        columns.push_back({{s.get()}, fit.width, fit.least});
    }
    return columns;
}

void DeviceBody::relayout() {
    resized();
    for (const auto& s : sections_) s->resized();
}

float DeviceBody::widthFor(float height) {
    float width = 0.0f;
    for (const auto& c : columnsFor(height)) width += c.width + kGap;
    return std::max(0.0f, width - kGap);
}

void DeviceBody::resized() {
    const float h = area().h;
    auto columns = columnsFor(h);
    float natural = -kGap;
    for (const auto& c : columns) natural += c.width + kGap;
    if (const float room = area().w - natural; room > 0.0f && !columns.empty())        // small devices have a card that is wider than they need
        for (auto& c : columns) c.width += room * c.width / (natural - kGap * static_cast<float>(columns.size() - 1));
    float x = 0.0f;
    for (const auto& column : columns) {
        const int x0 = juce::roundToInt(x), w = juce::roundToInt(x + column.width) - x0;
        // Every section gets what it needs. The rest goes to those that can use it, then to all alike.
        std::vector<float> heights;
        float spare = h - kGap * static_cast<float>(column.sections.size() - 1);
        for (Section* s : column.sections) {
            s->setSize(w, std::max(1, s->getHeight()));     // best() counts rows at the width it has
            heights.push_back(s->fitWidth(static_cast<float>(w)).least);
            spare -= heights.back();
        }
        float wishes = 0.0f;
        for (std::size_t i = 0; i < heights.size(); ++i) wishes += std::max(0.0f, column.sections[i]->best() - heights[i]);
        const float share = wishes > 0.0f ? std::clamp(spare / wishes, 0.0f, 1.0f) : 0.0f, rest = std::max(0.0f, spare - share * wishes) / static_cast<float>(heights.size());
        float y = 0.0f;
        for (std::size_t i = 0; i < heights.size(); ++i) {
            const float high = heights[i] + share * std::max(0.0f, column.sections[i]->best() - heights[i]) + rest;
            const int y0 = juce::roundToInt(y);
            column.sections[i]->setBounds(x0, y0, w, std::max(1, std::min(juce::roundToInt(y + high), getHeight()) - y0));
            y += high + kGap;
        }
        x += column.width + kGap;
    }
    for (const auto& [mine, leader] : alternatives_) mine->setBounds(leader->getBounds());
}

std::unique_ptr<DeviceBody> createDeviceBody(DeviceLink& link) {
    using Make = bodies::Body (*)(DeviceLink&);
    static constexpr std::pair<std::string_view, Make> kBodies[] = {
        {"chip", bodies::chip}, {"fm", bodies::fm}, {"poly", bodies::poly},
        {"eq", bodies::eq}, {"filter", bodies::filter},
        {"compressor", bodies::compressor}, {"limiter", bodies::limiter}, {"gate", bodies::gate}, {"transient", bodies::transient}, {"ducker", bodies::ducker},
        {"saturator", bodies::saturator}, {"crusher", bodies::crusher}, {"lofi", bodies::lofi},
        {"delay", bodies::delay}, {"reverb", bodies::reverb},
        {"chorus", bodies::chorus}, {"flanger", bodies::flanger}, {"phaser", bodies::phaser}, {"tremolo", bodies::tremolo}, {"stutter", bodies::stutter}, {"stereo", bodies::stereo},
        {"drums", bodies::drums}, {"sampler", bodies::sampler}, {"soundfont", bodies::soundFont}, {"pluck", bodies::pluck},
        {"arp", bodies::arp}, {"chord", bodies::chord}, {"scale", bodies::scale}, {"note_echo", bodies::noteEcho}, {"humanize", bodies::humanize},
    };
    if (link.device().isPlugin()) return bodies::plugin(link);
    if (link.spec == nullptr) return bodies::unknown(link);
    for (const auto& [type, make] : kBodies)
        if (type == link.spec->type) return make(link);
    return bodies::generic(link);
}

}  // namespace bitlody::ui
