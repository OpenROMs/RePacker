#pragma once

#include "repacker/byte_buffer.h"
#include "repacker/log.h"

#include <filesystem>

namespace repacker {

bool is_mode2_2352(const ByteBuffer& image);
bool is_mode2_cue(const std::filesystem::path& cue);
std::filesystem::path mode2_cue_bin_path(const std::filesystem::path& cue);

void unpack_mode2(const std::filesystem::path& image, const std::filesystem::path& output_dir,
                  Progress* progress = nullptr);
void pack_mode2(const std::filesystem::path& directory, const std::filesystem::path& output,
                Progress* progress = nullptr);

} // namespace repacker
