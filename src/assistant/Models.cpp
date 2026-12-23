#include "assistant/Models.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace bitlody::assistant {

const std::vector<ModelInfo>& claudeModels() {
    static const std::vector<ModelInfo> models = {
        {"claude-opus-5-6", "Opus 5.6", {"Best choice for making music", "最适合创作，推荐"}, {4.0, 20.0, 0.20, 5.0}, true},
        {"claude-sonnet-5-6", "Sonnet 5.6", {"Quicker, half the price", "更快，价格减半"}, {2.0, 10.0, 0.10, 2.5}, true},
        {"claude-haiku-5-5", "Haiku 5.5", {"Small edits, almost free", "适合小改动，几乎不花钱"}, {0.10, 0.50, 0.01, 0.125}, false},
        {"claude-fable-5-2", "Fable 5.2", {"For the hardest tasks, twice the price", "最强，适合最难的任务，价格翻倍"}, {8.0, 40.0, 0.20, 10.0}, true},
        {"claude-opus-5-5", "Opus 5.5", {"For organizations without data retention", "适合不允许保留数据的组织"}, {4.0, 20.0, 0.20, 5.0}, true},
    };
    return models;
}

const ModelInfo* findModel(std::string_view id) {
    const auto& models = claudeModels();
    const auto it = std::find_if(models.begin(), models.end(), [&](const ModelInfo& m) { return m.id == id; });
    return it == models.end() ? nullptr : &*it;
}

std::string modelName(const std::string& id) {
    if (const ModelInfo* known = findModel(id)) return known->name;
    const auto folder = id.rfind('/');      // "openai/gpt-oss-20b"
    return folder == std::string::npos ? id : id.substr(folder + 1);
}

std::optional<double> costOf(const std::string& model, const Usage& usage) {
    // An older model may take over a request; those that do cost this much.
    static constexpr Price kOlderOpus{5.0, 25.0, 0.50, 6.25}, kOlderSonnet{2.0, 10.0, 0.20, 2.5};
    const ModelInfo* known = findModel(model);
    Price p;
    if (known) p = known->price;
    else if (startsWith(model, "claude-opus-5") || startsWith(model, "claude-opus-4")) p = kOlderOpus;
    else if (startsWith(model, "claude-sonnet-5")) p = kOlderSonnet;
    else return std::nullopt;

    double factor = 1.0;
    static constexpr std::int64_t kLongPrompt = 100000;
    if (model == "claude-haiku-5-5" && usage.input + usage.cacheRead + usage.cacheWrite > kLongPrompt) factor = 5.0;
    return factor * 1e-6 * (static_cast<double>(usage.input) * p.input + static_cast<double>(usage.output) * p.output
                            + static_cast<double>(usage.cacheRead) * p.cacheRead + static_cast<double>(usage.cacheWrite) * p.cacheWrite);
}

namespace {
std::string number(const char* format, double value) {
    char text[48];
    std::snprintf(text, sizeof text, format, value);
    return text;
}
}  // namespace

std::string costText(double dollars) {
    if (dollars > 0.0 && dollars < 0.01) return "<$0.01";
    return number(dollars < 100.0 ? "$%.2f" : "$%.0f", dollars);
}

std::string tokenText(std::int64_t tokens) {
    const double n = static_cast<double>(tokens);
    if (tokens < 1000) return std::to_string(tokens);
    if (n < 99950.0) return number("%.1fk", n / 1000.0);
    if (n < 999500.0) return number("%.0fk", n / 1000.0);
    return number("%.1fM", n / 1e6);
}

}  // namespace bitlody::assistant
