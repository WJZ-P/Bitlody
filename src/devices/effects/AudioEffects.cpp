#include "devices/effects/Registry.h"

namespace bitlody {

// In the order in which the browser lists them.
void addAudioEffects(std::vector<DeviceSpec>& list) {
    fx::addEq(list);
    fx::addFilter(list);
    fx::addCompressor(list);
    fx::addLimiter(list);
    fx::addGate(list);
    fx::addTransient(list);
    fx::addDucker(list);
    fx::addSaturator(list);
    fx::addCrusher(list);
    fx::addLoFi(list);
    fx::addDelay(list);
    fx::addReverb(list);
    fx::addChorus(list);
    fx::addFlanger(list);
    fx::addPhaser(list);
    fx::addTremolo(list);
    fx::addStutter(list);
    fx::addStereo(list);
}

}  // namespace bitlody
