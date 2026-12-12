#pragma once

#include <cstdint>
#include <ostream>
#include <string>

namespace repacker {

class Log {
public:
    Log(std::ostream& out, std::ostream& err, bool quiet, bool verbose)
        : out_(out), err_(err), quiet_(quiet), verbose_(verbose) {}

    void info(const std::string& message);
    void detail(const std::string& message);
    void warn(const std::string& message);
    void error(const std::string& message);

    bool quiet() const noexcept { return quiet_; }
    bool verbose() const noexcept { return verbose_; }
    std::ostream& out() noexcept { return out_; }
    std::ostream& err() noexcept { return err_; }

private:
    std::ostream& out_;
    std::ostream& err_;
    bool quiet_ = false;
    bool verbose_ = false;
};

// Emits `Progress: XX%` lines at every whole-percent change. Steps can be
// advanced in bulk so parsers only see useful granularity.
class Progress {
public:
    Progress(std::ostream& out, bool enabled);

    void set_total(std::uint64_t total);
    void set(std::uint64_t current);
    void advance(std::uint64_t amount = 1);
    void finish();

    int percent() const noexcept { return percent_; }
    std::uint64_t total() const noexcept { return total_; }
    std::uint64_t current() const noexcept { return current_; }

private:
    void update();

    std::ostream& out_;
    bool enabled_ = false;
    std::uint64_t total_ = 0;
    std::uint64_t current_ = 0;
    int percent_ = -1;
};

} // namespace repacker
