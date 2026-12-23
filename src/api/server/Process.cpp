#include "api/server/Process.h"

#include <juce_core/juce_core.h>

#if JUCE_WINDOWS
 #include <process.h>
#else
 #include <unistd.h>
#endif

namespace bitlody::server {

int processId() noexcept {
   #if JUCE_WINDOWS
    return _getpid();
   #else
    return static_cast<int>(getpid());
   #endif
}

}  // namespace bitlody::server
