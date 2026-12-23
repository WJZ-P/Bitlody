#include "devices/chip/ChipInstruments.h"

#include <vector>

namespace bitlody {

void addChipInstruments(std::vector<DeviceSpec>& list) {
    list.push_back(chipSynthSpec());
    list.push_back(fmSynthSpec());
    list.push_back(drumMachineSpec());
}

}  // namespace bitlody
