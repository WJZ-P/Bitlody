#pragma once
// Another program, for tests that go through real pipes.
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace bitlody::test {

class Child {
public:
    Child(const std::string& program, const std::vector<std::string>& arguments, const std::map<std::string, std::string>& environment = {});
    ~Child();                           // ends it if it still runs

    bool started() const;
    bool write(const std::string& text);        // to its input
    void closeInput();
    std::string output() const, errors() const; // everything so far
    std::optional<int> exitCode() const;        // once it has ended and all of its output was read
    void kill();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace bitlody::test
