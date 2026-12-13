#pragma once

#include "repacker/fingerprint.h"
#include "repacker/json.h"
#include "repacker/log.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace repacker {

struct OperationOptions {
    bool force = false;
    bool json = false;
    std::string byte_order; // N64 output order: z64, v64 or n64 (empty preserves input)
    Progress* progress = nullptr;
    Log* log = nullptr;
};

struct OperationResult {
    std::string command;
    DetectionResult detection;
    std::string input;
    std::string output;
    std::uint64_t bytes = 0;
    std::vector<std::string> files;
    int progress = 100;

    Json to_json() const;
};

OperationResult unpack_path(const std::filesystem::path& input,
                            const std::filesystem::path& output,
                            const OperationOptions& options = {});

OperationResult pack_path(const std::filesystem::path& input,
                          const std::filesystem::path& output,
                          const OperationOptions& options = {});

} // namespace repacker
