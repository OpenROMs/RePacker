#include "repacker/log.h"

namespace repacker {

void Log::info(const std::string& message) {
    if (!quiet_) out_ << message << '\n';
}

void Log::detail(const std::string& message) {
    if (!quiet_ && verbose_) out_ << message << '\n';
}

void Log::warn(const std::string& message) {
    if (!quiet_) err_ << "warning: " << message << '\n';
}

void Log::error(const std::string& message) { err_ << "error: " << message << '\n'; }

Progress::Progress(std::ostream& out, bool enabled) : out_(out), enabled_(enabled) {
    if (enabled_) {
        percent_ = 0;
        out_ << "Progress: 0%" << '\n';
    }
}

void Progress::set_total(std::uint64_t total) {
    total_ = total;
    update();
}

void Progress::set(std::uint64_t current) {
    current_ = current;
    update();
}

void Progress::advance(std::uint64_t amount) {
    current_ += amount;
    update();
}

void Progress::finish() {
    if (!enabled_) return;
    current_ = total_ > 0 ? total_ : current_;
    if (percent_ != 100) {
        percent_ = 100;
        out_ << "Progress: 100%" << '\n';
    }
}

void Progress::update() {
    if (!enabled_ || total_ == 0) return;
    std::uint64_t capped = current_ > total_ ? total_ : current_;
    const int percent = static_cast<int>((capped * 100) / total_);
    if (percent != percent_) {
        percent_ = percent;
        out_ << "Progress: " << percent << '%' << '\n';
    }
}

} // namespace repacker
