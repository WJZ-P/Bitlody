#pragma once
// Factory presets of the instruments in this folder. All of them sound at the written pitch, except for
// some sound effects.
#include "devices/Device.h"

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::chip {

std::vector<DevicePreset> chipPresets();
std::vector<DevicePreset> fmPresets(const std::vector<ParamSpec>& params);
std::vector<DevicePreset> drumPresets();

// ---- For the tables
struct PresetCategory { const char* name; const char* nameZh; };
inline constexpr PresetCategory kLead{"Lead", "主音"}, kBass{"Bass", "贝斯"}, kArp{"Arp", "琶音"}, kBell{"Bell", "铃音"}, kPad{"Pad", "铺底"},
    kPluck{"Pluck", "拨奏"}, kKeys{"Keys", "键盘"}, kOrgan{"Organ", "风琴"}, kMallet{"Mallet", "槌击"}, kBrass{"Brass", "铜管"}, kStrings{"Strings", "弦乐"},
    kEffect{"FX", "音效"}, kKit{"Kit", "鼓组"};

inline DevicePreset makePreset(const char* name, const char* nameZh, PresetCategory category, std::map<std::string, double> params, Json state = {}) {
    return {name, nameZh, category.name, category.nameZh, std::move(params), std::move(state)};
}

}  // namespace bitlody::chip
