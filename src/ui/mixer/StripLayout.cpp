#include "ui/mixer/StripLayout.h"

#include "ui/mixer/DeviceSlots.h"
#include "ui/mixer/SendBank.h"

#include <algorithm>
#include <tuple>

namespace bitlody::ui::mixer {

namespace {

constexpr int kLeastFader = 94;                  // nothing may make the fader shorter than this
constexpr int kGoodFader = 130;                  // extras have to leave this much
constexpr int kLongFader = 185;                  // from here on more rows for devices are worth more than a longer fader
constexpr int kUsualRows = 3, kMostRows = 8;

int slotsHeight(int rows) noexcept { return rows > 0 ? rows * DeviceSlots::kPitch + DeviceSlots::kAddBar - 1 : 0; }

void placeColumns(StripLayout& l) noexcept {
    const int numbers = l.numbersX >= 0 ? 18 : 0, bars = 2 * l.barWidth + l.barGap;
    const int gap = l.size == StripWidth::narrow ? 3 : 4, marks = 4, handle = 22;
    const int all = handle + gap + numbers + marks + gap + bars;
    const int left = (l.width - all) / 2;
    l.faderWidth = std::min(36, 2 * left + handle);
    l.faderX = left + handle / 2 - l.faderWidth / 2;
    l.numbersX = numbers > 0 ? left + handle + gap + numbers - 2 : -1;
    l.marksX = left + handle + gap + numbers;
    l.meterX = l.marksX + marks + gap;
}

}  // namespace

bool operator==(const StripLayout& a, const StripLayout& b) noexcept {
    const auto all = [](const StripLayout& l) { return std::tie(l.size, l.width, l.height, l.slotsY, l.slotRows, l.sendsY, l.sendsHeight, l.panY, l.faderY, l.faderHeight, l.levelY, l.pillsY, l.outputY, l.inset, l.faderX, l.meterX, l.barWidth, l.numbersX); };
    return all(a) == all(b);
}

int widthOf(StripWidth size) noexcept { return size == StripWidth::narrow ? 56 : size == StripWidth::wide ? 116 : 78; }

StripLayout layOutStrip(StripWidth size, const StripNeeds& needs) noexcept {
    StripLayout l;
    l.size = size;
    l.width = widthOf(size);
    l.height = needs.height;
    l.inset = size == StripWidth::narrow ? 4 : size == StripWidth::wide ? 7 : 5;
    l.barWidth = size == StripWidth::narrow ? 5 : size == StripWidth::wide ? 8 : 6;
    l.barGap = size == StripWidth::narrow ? 1 : 2;
    l.numbersX = size == StripWidth::wide ? 0 : -1;
    placeColumns(l);

    constexpr int top = StripLayout::kHeader + 5, bottom = StripLayout::kLevel + 1 + StripLayout::kPills + 5;
    int free = needs.height - top - bottom;
    const auto take = [&free](int height, int leaves) {
        if (free - height < leaves) return false;
        free -= height;
        return true;
    };
    constexpr int pan = StripLayout::kPan + 4, output = StripLayout::kOutput + 2;
    const int sends = SendBank::heightFor(needs.returns, l.contentWidth()) + 2;
    const bool hasPan = needs.parts.pan && take(pan, kLeastFader);
    if (needs.parts.devices) {
        if (take(slotsHeight(2), kLeastFader)) l.slotRows = 2;
        else if (take(slotsHeight(1), kLeastFader)) l.slotRows = 1;
    }
    const bool hasSends = needs.parts.sends && take(sends, kLeastFader);
    const bool hasOutput = needs.parts.output && take(output, kGoodFader);
    if (l.slotRows == 2)
        while (l.slotRows < kMostRows && take(DeviceSlots::kPitch, l.slotRows < kUsualRows ? kGoodFader : kLongFader)) ++l.slotRows;

    int y = top;
    l.slotsY = y;
    y += slotsHeight(l.slotRows);
    if (hasSends) {
        l.sendsY = y;
        l.sendsHeight = sends - 2;
        y += sends;
    }
    if (hasPan) {
        l.panY = y;
        y += pan;
    }
    l.faderY = y;
    l.faderHeight = std::max(40, free);
    y += l.faderHeight + 1;
    l.levelY = y;
    y += StripLayout::kLevel;
    l.pillsY = y;
    y += StripLayout::kPills;
    if (hasOutput) l.outputY = y + 1;
    return l;
}

StripLayout masterLayout(const StripLayout& strips, bool wide) noexcept {
    StripLayout l = strips;
    if (wide) {
        l.width = 104;
        l.inset = 6;
        l.barWidth = 9;
        l.barGap = 2;
        l.numbersX = 0;
        l.size = StripWidth::wide;
        placeColumns(l);
    }
    if (l.slotRows > 0) l.slotRows += (l.sendsHeight + 2) / DeviceSlots::kPitch;
    l.sendsHeight = 0;
    return l;
}

}  // namespace bitlody::ui::mixer
