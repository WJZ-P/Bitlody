// The test program is the scanner program of its own tests, too: started with --scan-plugin it loads one
// plug-in and exits. This needs a main() of our own, so Catch2 is compiled in here without its main(), and
// the linker takes nothing from the library that the other test programs use.
#define CATCH_AMALGAMATED_CUSTOM_MAIN
#include <catch_amalgamated.cpp>

#define BITLODY_NOALLOC_IMPLEMENTATION
#include "support/NoAlloc.h"

#include "host/PluginHost.h"

int main(int argc, char* argv[]) {
    juce::StringArray args;
   #if JUCE_WINDOWS
    args = juce::JUCEApplicationBase::getCommandLineParameterArray();   // argv is not Unicode there
   #else
    for (int i = 1; i < argc; ++i) args.add(juce::String::fromUTF8(argv[i]));
   #endif
    const juce::ScopedJuceInitialiser_GUI juce;
    if (bitlody::PluginHost::runScannerCommand(args)) return 0;
    return Catch::Session().run(argc, argv);
}
