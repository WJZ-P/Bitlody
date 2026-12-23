#define BITLODY_NOALLOC_IMPLEMENTATION
#include "support/NoAlloc.h"

#include "Rig.h"

namespace bitlody::testing {

void Rig::process(float* left, float* right) {
    const NoAllocScope guard;
    device->process(info, buffer_, left, right);
    allocations += guard.count();
}

}  // namespace bitlody::testing
