#pragma once

#include <stdexcept>
#include <string>
#include <utility>

namespace repacker {

class Error : public std::runtime_error {
public:
    explicit Error(const std::string& message) : std::runtime_error(message) {}
};

class UsageError : public Error {
public:
    explicit UsageError(const std::string& message) : Error(message) {}
};

// Raised when an operation requires an external tool (keys, proprietary
// formats) and RePacker intentionally refuses to guess.
class DelegationError : public Error {
public:
    DelegationError(std::string tool, const std::string& message)
        : Error(message), tool_(std::move(tool)) {}

    const std::string& tool() const noexcept { return tool_; }

private:
    std::string tool_;
};

} // namespace repacker
