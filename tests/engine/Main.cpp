// What the whole test program shares: a message manager for everything that uses timers and asynchronous
// calls, and the counting of memory allocations.
#define BITLODY_NOALLOC_IMPLEMENTATION
#include "support/NoAlloc.h"

#include <catch_amalgamated.hpp>
#include <juce_events/juce_events.h>

#include <memory>

namespace {

class JuceForTests final : public Catch::EventListenerBase {
public:
    using EventListenerBase::EventListenerBase;
    void testRunStarting(const Catch::TestRunInfo&) override { juce_ = std::make_unique<juce::ScopedJuceInitialiser_GUI>(); }
    void testRunEnded(const Catch::TestRunStats&) override { juce_.reset(); }

private:
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> juce_;
};

}  // namespace

CATCH_REGISTER_LISTENER(JuceForTests)
