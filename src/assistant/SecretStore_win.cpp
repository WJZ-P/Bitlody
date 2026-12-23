#include "assistant/SecretStore.h"

#include <juce_core/juce_core.h>

#if JUCE_WINDOWS

#ifndef NOMINMAX
 #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <wincred.h>

#include <vector>

#pragma comment(lib, "advapi32.lib")

namespace bitlody::assistant {

namespace {

// "Bitlody/anthropic" in the Credential Manager, under "Generic credentials".
class CredentialManager final : public SecretStore {
public:
    bool set(const std::string& name, const std::string& secret) override {
        if (secret.size() > CRED_MAX_CREDENTIAL_BLOB_SIZE) return false;
        const juce::String target = targetOf(name);
        std::vector<unsigned char> blob(secret.begin(), secret.end());
        std::wstring targetText = target.toWideCharPointer(), user = L"Bitlody";
        CREDENTIALW c = {};
        c.Type = CRED_TYPE_GENERIC;
        c.TargetName = targetText.data();
        c.CredentialBlobSize = static_cast<DWORD>(blob.size());
        c.CredentialBlob = blob.data();
        c.Persist = CRED_PERSIST_LOCAL_MACHINE;     // this user on this computer; it does not travel with a roaming profile
        c.UserName = user.data();
        return CredWriteW(&c, 0) != FALSE;
    }

    std::optional<std::string> get(const std::string& name) override {
        PCREDENTIALW found = nullptr;
        if (CredReadW(targetOf(name).toWideCharPointer(), CRED_TYPE_GENERIC, 0, &found) == FALSE || found == nullptr) return std::nullopt;
        std::string secret(reinterpret_cast<const char*>(found->CredentialBlob), found->CredentialBlobSize);
        CredFree(found);
        return secret;
    }

    bool has(const std::string& name) override { return get(name).has_value(); }
    void remove(const std::string& name) override { CredDeleteW(targetOf(name).toWideCharPointer(), CRED_TYPE_GENERIC, 0); }

private:
    static juce::String targetOf(const std::string& name) { return "Bitlody/" + juce::String::fromUTF8(name.data(), static_cast<int>(name.size())); }
};

}  // namespace

std::shared_ptr<SecretStore> systemSecrets() { return std::make_shared<CredentialManager>(); }

}  // namespace bitlody::assistant

#endif
