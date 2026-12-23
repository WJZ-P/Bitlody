#pragma once
// The models of Claude that can be chosen, and what their tokens cost.
#include "assistant/Chat.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bitlody::assistant {

struct Price {                              // US dollars for a million tokens
    double input = 0.0, output = 0.0, cacheRead = 0.0, cacheWrite = 0.0;
};

struct ModelInfo {
    std::string id;                         // "claude-opus-5-6"
    std::string name;                       // "Opus 5.6"
    Words note;                             // what it is good for
    Price price;
    bool fallback = true;                   // another model may take over a request that its safety checks decline
};

// Offered in the menu, the best choice for most first.
const std::vector<ModelInfo>& claudeModels();
inline constexpr const char* kDefaultClaude = "claude-opus-5-6";
const ModelInfo* findModel(std::string_view id);

// "Opus 5.6" for known models, otherwise the id without what nobody reads: "gpt-oss:20b".
std::string modelName(const std::string& id);

// What an answer has cost; nothing for models whose price is not known.
std::optional<double> costOf(const std::string& model, const Usage& usage);
std::string costText(double dollars);                       // "$0.03", "<$0.01"
std::string tokenText(std::int64_t tokens);                 // "950", "12.3k", "1.2M"

}  // namespace bitlody::assistant
