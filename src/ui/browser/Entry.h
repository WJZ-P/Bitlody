#pragma once
// What a row of the browser stands for. Every row has a key, and favourites and recent items are remembered by it:
//
//   "device:chip"   "preset:chip\tSquare Lead"   "plugin:<identifier>"   "file:/Samples/kick.wav"   "folder:/Samples/Drums"
//   "media:f3"      "clip:c12"                   "failed:Broken.vst3 crashed while it was loaded"
//   "group:bass"  (a folder that only exists in the browser)
//
// One tree can show the same thing twice, for example under "Recent" and in its folder. Their keys have to differ, so
// one gets the name of its place in front: placed("recent", key). Entry::parse() skips that part.
#include <string>
#include <string_view>

namespace bitlody::ui::browser {

struct Entry {
    enum class Kind { none, group, device, preset, plugin, failed, file, folder, media, clip };
    Kind kind = Kind::none;
    std::string id;                 // type of the device, identifier of the plug-in, path, id in the song, name of the group;
                                    // of a plug-in that failed: what the scan says about it
    std::string preset;             // its English name; for presets only

    static Entry parse(std::string_view key);
    static Kind kindOf(std::string_view key) noexcept;      // the same without the rest, for every row of every picture
    std::string key() const;
    bool instrumentFile() const noexcept;

    friend bool operator==(const Entry& a, const Entry& b) { return a.kind == b.kind && a.id == b.id && a.preset == b.preset; }
};

bool isInstrumentFile(std::string_view path) noexcept;
std::string placed(std::string_view place, std::string_view key);
std::string_view bareKey(std::string_view key) noexcept;            // without the place

}  // namespace bitlody::ui::browser
