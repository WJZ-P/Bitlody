#pragma once
// The instruments of this folder. AnalogInstruments.cpp puts them into the device catalog; the UI and the
// API find them there by type: "poly", "sampler", "soundfont", "pluck".
#include "devices/Device.h"

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::analog {

DeviceSpec polySynthSpec();
DeviceSpec samplerSpec();
DeviceSpec soundFontSpec();
DeviceSpec pluckSpec();

// Factory sounds, kept apart from the engines because there are many of them.
std::vector<DevicePreset> polySynthPresets();
std::vector<DevicePreset> pluckPresets();

inline DevicePreset makePreset(std::string name, std::string nameZh, std::string category, std::string categoryZh, std::map<std::string, double> params) {
    DevicePreset p;
    p.name = std::move(name);
    p.nameZh = std::move(nameZh);
    p.category = std::move(category);
    p.categoryZh = std::move(categoryZh);
    p.params = std::move(params);
    return p;
}

}  // namespace bitlody::analog
