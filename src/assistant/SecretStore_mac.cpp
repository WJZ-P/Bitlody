#include "assistant/SecretStore.h"

#include <juce_core/juce_core.h>

#if JUCE_MAC

#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>

namespace bitlody::assistant {

namespace {

// Owns what a function of Core Foundation has created.
template <class Ref>
class Owned {
public:
    explicit Owned(Ref ref) : ref_(ref) {}
    ~Owned() { if (ref_ != nullptr) CFRelease(ref_); }
    Owned(const Owned&) = delete;
    Owned& operator=(const Owned&) = delete;
    Ref get() const noexcept { return ref_; }

private:
    Ref ref_;
};

CFStringRef makeText(const std::string& s) { return CFStringCreateWithBytes(nullptr, reinterpret_cast<const UInt8*>(s.data()), static_cast<CFIndex>(s.size()), kCFStringEncodingUTF8, false); }

class Keychain final : public SecretStore {
public:
    bool set(const std::string& name, const std::string& secret) override {
        const Owned<CFDataRef> data(CFDataCreate(nullptr, reinterpret_cast<const UInt8*>(secret.data()), static_cast<CFIndex>(secret.size())));
        // A new entry instead of a changed one: then it belongs to the program as it is now, and macOS does not ask.
        remove(name);
        const Owned<CFMutableDictionaryRef> entry(query(name));
        const Owned<CFStringRef> label(makeText("Bitlody"));
        CFDictionarySetValue(entry.get(), kSecAttrLabel, label.get());
        CFDictionarySetValue(entry.get(), kSecValueData, data.get());
        return SecItemAdd(entry.get(), nullptr) == errSecSuccess;
    }

    std::optional<std::string> get(const std::string& name) override {
        const Owned<CFMutableDictionaryRef> wanted(query(name));
        CFDictionarySetValue(wanted.get(), kSecReturnData, kCFBooleanTrue);
        CFTypeRef found = nullptr;
        if (SecItemCopyMatching(wanted.get(), &found) != errSecSuccess || found == nullptr) return std::nullopt;
        const Owned<CFDataRef> data(static_cast<CFDataRef>(found));
        return std::string(reinterpret_cast<const char*>(CFDataGetBytePtr(data.get())), static_cast<std::size_t>(CFDataGetLength(data.get())));
    }

    bool has(const std::string& name) override {
        const Owned<CFMutableDictionaryRef> wanted(query(name));
        CFDictionarySetValue(wanted.get(), kSecReturnAttributes, kCFBooleanTrue);
        CFTypeRef found = nullptr;
        const bool exists = SecItemCopyMatching(wanted.get(), &found) == errSecSuccess;
        const Owned<CFTypeRef> release(found);
        return exists;
    }

    void remove(const std::string& name) override {
        const Owned<CFMutableDictionaryRef> wanted(query(name));
        SecItemDelete(wanted.get());
    }

private:
    static CFMutableDictionaryRef query(const std::string& name) {
        const Owned<CFStringRef> service(makeText("app.bitlody.assistant")), account(makeText(name));
        CFMutableDictionaryRef q = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
        CFDictionarySetValue(q, kSecClass, kSecClassGenericPassword);
        CFDictionarySetValue(q, kSecAttrService, service.get());
        CFDictionarySetValue(q, kSecAttrAccount, account.get());
        return q;
    }
};

}  // namespace

std::shared_ptr<SecretStore> systemSecrets() { return std::make_shared<Keychain>(); }

}  // namespace bitlody::assistant

#endif
