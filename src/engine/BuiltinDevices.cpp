#include "devices/Device.h"

namespace bitlody {

// Each group of devices adds its specs in one place, in src/devices/<group>/.
void addChipInstruments(std::vector<DeviceSpec>&);     // chip, fm, drums
void addAnalogInstruments(std::vector<DeviceSpec>&);   // poly, sampler, soundfont, pluck
void addAudioEffects(std::vector<DeviceSpec>&);
void addNoteEffects(std::vector<DeviceSpec>&);

const std::vector<DeviceSpec>& builtinDevices() {
    static const std::vector<DeviceSpec> all = [] {
        std::vector<DeviceSpec> list;
        addChipInstruments(list);
        addAnalogInstruments(list);
        addNoteEffects(list);
        addAudioEffects(list);
        return list;
    }();
    return all;
}

const DeviceSpec* findDeviceSpec(std::string_view type) noexcept {
    for (const auto& d : builtinDevices())
        if (d.type == type) return &d;
    return nullptr;
}

}  // namespace bitlody
