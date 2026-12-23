#pragma once
// Keeps API keys where the operating system keeps passwords: in the Keychain on macOS, in the Credential Manager
// on Windows. They are never written into a song, the settings or a log. Any thread; reading may wait for the user,
// because macOS asks before it gives a key to a program that has changed since it stored it.
#include <memory>
#include <optional>
#include <string>

namespace bitlody::assistant {

class SecretStore {
public:
    virtual ~SecretStore() = default;
    virtual bool set(const std::string& name, const std::string& secret) = 0;       // false when the system refuses
    virtual std::optional<std::string> get(const std::string& name) = 0;
    virtual bool has(const std::string& name) = 0;                                  // never asks the user
    virtual void remove(const std::string& name) = 0;
};

std::shared_ptr<SecretStore> systemSecrets();       // null when this system has no such place
std::shared_ptr<SecretStore> memorySecrets();       // forgotten at the end; for tests and temporary sessions

}  // namespace bitlody::assistant
