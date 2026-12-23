#pragma once
// Where everything is inside of a strip. All strips of the mixer share one layout, so that knobs, faders and
// meters stand in line. It does not depend on the number of devices: otherwise all faders would jump whenever somebody
// adds one. Pure geometry, in units.
//
// When the panel gets lower, parts disappear one after the other: first the output and spare rows for devices, then the
// sends, the devices and at last the pan. Fader and meter are always there.

namespace bitlody::ui::mixer {

enum class StripWidth { narrow, normal, wide };

// What people want to see. A part can still be missing when there is no room.
struct Parts {
    bool devices = true, sends = true, pan = true, output = true;
    friend bool operator==(const Parts& a, const Parts& b) noexcept { return a.devices == b.devices && a.sends == b.sends && a.pan == b.pan && a.output == b.output; }
};

struct StripLayout {
    StripWidth size = StripWidth::normal;
    int width = 78, height = 300;

    static constexpr int kHeader = 20, kPan = 16, kLevel = 14, kPills = 20, kOutput = 15;
    int slotsY = 0, slotRows = 0;                // no rows: not shown
    int sendsY = 0, sendsHeight = 0;             // 0: not shown
    int panY = -1;                               // -1: not shown
    int faderY = 0, faderHeight = 100;           // of the view; the handle travels 18 less
    int levelY = 0, pillsY = 0;
    int outputY = -1;

    int inset = 5;                               // from the edge of the strip to its content
    int faderX = 0, faderWidth = 36;             // the fader sits in the middle of this column
    int meterX = 0;                              // of the first bar
    int barWidth = 6, barGap = 2;
    int numbersX = -1;                           // right edge of the numbers of the scale, -1: only marks
    int marksX = 0;

    int contentWidth() const noexcept { return width - 2 * inset; }
    friend bool operator==(const StripLayout& a, const StripLayout& b) noexcept;
};

struct StripNeeds {
    int height = 300;
    int returns = 0;
    Parts parts;
};

int widthOf(StripWidth size) noexcept;
StripLayout layOutStrip(StripWidth size, const StripNeeds& needs) noexcept;
// The master has no sends, so its devices get that room too, and it is a little wider for its larger meter.
StripLayout masterLayout(const StripLayout& strips, bool wide) noexcept;

}  // namespace bitlody::ui::mixer
