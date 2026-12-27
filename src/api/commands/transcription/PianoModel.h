#pragma once
// The pinned optional piano model. Discovery never walks directories. Only an explicitly
// approved reference is passed to the separate CPU worker, which checks the digest again.
#include "api/commands/Commands.h"
#include "dsp/Transcription.h"

#include <string>
#include <vector>

namespace bitlody::cmd::transcription {

constexpr const char* kPiano = "piano.kong.fp32";
struct Model {
    juce::File file;
    bool approved = false;
};

struct Pedal { double time; int value; };

Model localModel(Session& session);
// Run on the command worker. Returns metadata, and with nonempty audio, events and pedal pairs.
Result<Json> pianoWorker(const Model& model, const CallPtr& call, const std::vector<float>& samples = {});
Error modelError(const Json& status);
void addModelCommands(CommandRegistry&, const MemoryPtr&);

}  // namespace bitlody::cmd::transcription
