// Windows only: keeps crashing plug-ins from putting dialogs on the screen.
#include <juce_core/juce_core.h>

#if JUCE_WINDOWS

#include "host/PluginScanner.h"

#include <windows.h>

#include <cstdlib>

namespace bitlody::host {

static LONG WINAPI endProcess(EXCEPTION_POINTERS*) {
    TerminateProcess(GetCurrentProcess(), 3);
    return EXCEPTION_EXECUTE_HANDLER;
}

void suppressLoaderDialogs() { SetErrorMode(GetErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX); }

void suppressCrashDialogs() {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    SetUnhandledExceptionFilter(endProcess);
   #ifdef _MSC_VER
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
   #endif
}

}  // namespace bitlody::host

#endif
