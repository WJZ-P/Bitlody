#include "devices/effects/Registry.h"

namespace bitlody {

// In the order in which the browser lists them.
void addNoteEffects(std::vector<DeviceSpec>& list) {
    fx::addArp(list);
    fx::addChord(list);
    fx::addScale(list);
    fx::addNoteEcho(list);
    fx::addHumanize(list);
}

}  // namespace bitlody
