#pragma once
// Tab-separated UI resources. Missing regional translations fall back through the base
// language and then English. User data must never be looked up or converted as UI copy.
#include <functional>
#include <map>
#include <string>
#include <string_view>

namespace bitlody::ui {

class Strings {
public:
    explicit Strings(std::string_view table);
    std::string get(std::string_view key, std::string_view language) const;
    static const Strings& desktop();
private:
    struct Entry { std::string en, zh, traditional; };
    std::map<std::string, Entry, std::less<>> entries_;
};

}  // namespace bitlody::ui
