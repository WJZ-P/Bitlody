#include "devices/analog/Instruments.h"

namespace bitlody {

void addAnalogInstruments(std::vector<DeviceSpec>& list) {
    list.push_back(analog::polySynthSpec());
    list.push_back(analog::samplerSpec());
    list.push_back(analog::soundFontSpec());
    list.push_back(analog::pluckSpec());
}

}  // namespace bitlody
