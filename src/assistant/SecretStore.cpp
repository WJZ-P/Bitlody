#include "assistant/SecretStore.h"

#include <juce_core/juce_core.h>

#include <map>
#include <mutex>

namespace bitlody::assistant {

namespace {

class MemorySecrets final : public SecretStore {
public:
    bool set(const std::string& name, const std::string& secret) override {
        const std::lock_guard<std::mutex> lock(mutex_);
        secrets_[name] = secret;
        return true;
    }
    std::optional<std::string> get(const std::string& name) override {
        const std::lock_guard<std::mutex> lock(mutex_);
        const auto it = secrets_.find(name);
        return it == secrets_.end() ? std::nullopt : std::optional<std::string>(it->second);
    }
    bool has(const std::string& name) override { return get(name).has_value(); }
    void remove(const std::string& name) override {
        const std::lock_guard<std::mutex> lock(mutex_);
        secrets_.erase(name);
    }

private:
    std::mutex mutex_;
    std::map<std::string, std::string> secrets_;
};

}  // namespace

std::shared_ptr<SecretStore> memorySecrets() { return std::make_shared<MemorySecrets>(); }

#if !JUCE_MAC && !JUCE_WINDOWS
std::shared_ptr<SecretStore> systemSecrets() { return nullptr; }
#endif

}  // namespace bitlody::assistant
