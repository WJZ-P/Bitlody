#include "ui/Theme.h"

#include "BitlodyAssets.h"

#include <algorithm>
#include <string_view>

namespace bitlody::ui {

namespace {

struct ColorField { const char* name; Color Theme::*member; };

constexpr ColorField kColors[] = {
    {"window", &Theme::window}, {"panel", &Theme::panel}, {"panelHeader", &Theme::panelHeader}, {"inset", &Theme::inset},
    {"raised", &Theme::raised}, {"raisedHover", &Theme::raisedHover}, {"raisedPressed", &Theme::raisedPressed}, {"popup", &Theme::popup}, {"overlay", &Theme::overlay},
    {"line", &Theme::line}, {"lineSoft", &Theme::lineSoft}, {"highlight", &Theme::highlight}, {"shade", &Theme::shade}, {"shadow", &Theme::shadow},
    {"text", &Theme::text}, {"textDim", &Theme::textDim}, {"textFaint", &Theme::textFaint}, {"textOnAccent", &Theme::textOnAccent},
    {"accent", &Theme::accent}, {"accentSoft", &Theme::accentSoft}, {"play", &Theme::play}, {"record", &Theme::record}, {"mute", &Theme::mute}, {"solo", &Theme::solo},
    {"ai", &Theme::ai}, {"aiSoft", &Theme::aiSoft}, {"good", &Theme::good}, {"warn", &Theme::warn}, {"danger", &Theme::danger},
    {"lcd", &Theme::lcd}, {"lcdText", &Theme::lcdText}, {"lcdDim", &Theme::lcdDim},
    {"meterLow", &Theme::meterLow}, {"meterMid", &Theme::meterMid}, {"meterHigh", &Theme::meterHigh}, {"meterOff", &Theme::meterOff},
    {"gridBar", &Theme::gridBar}, {"gridBeat", &Theme::gridBeat}, {"gridSub", &Theme::gridSub}, {"laneA", &Theme::laneA}, {"laneB", &Theme::laneB},
    {"rowWhite", &Theme::rowWhite}, {"rowBlack", &Theme::rowBlack}, {"rowRoot", &Theme::rowRoot}, {"rowOutside", &Theme::rowOutside},
    {"keyWhite", &Theme::keyWhite}, {"keyBlack", &Theme::keyBlack}, {"keyText", &Theme::keyText}, {"keyDown", &Theme::keyDown},
    {"playhead", &Theme::playhead}, {"loop", &Theme::loop},
};

struct TrackField { const char* name; Color TrackColors::*member; };
constexpr TrackField kTrackColors[] = {
    {"base", &TrackColors::base}, {"clipHeader", &TrackColors::clipHeader}, {"clipTitle", &TrackColors::clipTitle}, {"clipTop", &TrackColors::clipTop},
    {"clipBottom", &TrackColors::clipBottom}, {"clipBorder", &TrackColors::clipBorder}, {"note", &TrackColors::note}, {"noteDim", &TrackColors::noteDim}, {"laneTint", &TrackColors::laneTint},
};

}  // namespace

void Theme::finish() {
    for (std::size_t i = 0; i < palette.size(); ++i) {
        TrackColors& t = tracks[i];
        const Color c = palette[i];
        const auto fallback = [](Color& slot, Color value) { if (!slot.visible()) slot = value; };
        fallback(t.base, c);
        fallback(t.clipHeader, c.mix(laneA, dark ? 0.12f : 0.0f));
        fallback(t.clipTitle, dark ? Color::hex(0x1f282e) : text);
        fallback(t.clipTop, c.mix(laneA, dark ? 0.52f : 0.45f));
        fallback(t.clipBottom, c.mix(laneA, dark ? 0.62f : 0.55f));
        fallback(t.clipBorder, dark ? c.mix(Color::hex(0x141a1e), 0.62f) : c.darker(0.35f));
        fallback(t.note, dark ? c.lighter(0.62f) : c.darker(0.55f));
        fallback(t.noteDim, t.note.mix(t.clipBottom, 0.6f));
        fallback(t.laneTint, c.withAlpha(dark ? 0.05f : 0.08f));
    }
}

Theme Theme::fromJson(const Json& j, std::string* error) {
    Theme t;
    std::string problems;
    const auto complain = [&](const std::string& what) { problems += (problems.empty() ? "" : "; ") + what; };
    t.id = j.value("id", std::string("unnamed"));
    t.name = j.value("name", t.id);
    t.nameZh = j.value("nameZh", t.name);
    t.dark = j.value("dark", true);
    const Json& colors = j.at("colors");
    for (const auto& f : kColors) {
        if (const auto it = colors.find(f.name); it != colors.end()) t.*f.member = Color::parse(it->get<std::string>());
        else complain(std::string("missing colour ") + f.name);
    }
    for (auto it = colors.begin(); it != colors.end(); ++it)
        if (std::none_of(std::begin(kColors), std::end(kColors), [&](const ColorField& f) { return it.key() == f.name; })) complain("unknown colour " + it.key());

    for (auto& c : t.tracks) c = TrackColors{{0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}, {0, 0, 0, 0}};
    const Json& tracks = j.at("tracks");
    if (tracks.size() != 16) complain("tracks must have 16 entries");
    for (std::size_t i = 0; i < std::min<std::size_t>(16, tracks.size()); ++i) {
        if (tracks[i].is_string()) {
            t.palette[i] = Color::parse(tracks[i].get<std::string>());
            continue;
        }
        for (const auto& f : kTrackColors)
            if (const auto it = tracks[i].find(f.name); it != tracks[i].end()) t.tracks[i].*f.member = Color::parse(it->get<std::string>());
        t.palette[i] = t.tracks[i].base;
    }
    if (const auto it = j.find("shape"); it != j.end()) {
        t.controlRadius = it->value("controlRadius", t.controlRadius);
        t.panelRadius = it->value("panelRadius", t.panelRadius);
        t.clipRadius = it->value("clipRadius", t.clipRadius);
        t.noteRadius = it->value("noteRadius", t.noteRadius);
        t.popupRadius = it->value("popupRadius", t.popupRadius);
        t.glow = it->value("glow", t.glow);
    }
    t.finish();
    if (error) *error = problems;
    return t;
}

const std::vector<Theme>& allThemes() {
    static const std::vector<Theme> themes = [] {
        std::vector<std::pair<int, Theme>> found;
        for (int i = 0; i < bitlody_assets::namedResourceListSize; ++i) {
            const std::string_view file = bitlody_assets::originalFilenames[i];
            if (file.size() < 11 || file.substr(file.size() - 11) != ".theme.json") continue;
            int size = 0;
            const char* data = bitlody_assets::getNamedResource(bitlody_assets::namedResourceList[i], size);
            const Json j = Json::parse(std::string_view(data, static_cast<std::size_t>(size)));
            found.emplace_back(j.value("order", 99), Theme::fromJson(j));
        }
        std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        std::vector<Theme> out;
        for (auto& [order, t] : found) out.push_back(std::move(t));
        if (out.empty()) out.emplace_back();
        return out;
    }();
    return themes;
}

const Theme& findTheme(const std::string& id) {
    for (const auto& t : allThemes())
        if (t.id == id) return t;
    return allThemes().front();
}

}  // namespace bitlody::ui
