#pragma once

#include "repacker/byte_buffer.h"
#include "repacker/log.h"

#include <filesystem>

namespace repacker {

bool is_exefs_image(const ByteBuffer& image);

void unpack_exefs(const std::filesystem::path& image,
                  const std::filesystem::path& output_dir, Progress* progress = nullptr);
void pack_exefs(const std::filesystem::path& directory, const std::filesystem::path& output,
                Progress* progress = nullptr);

} // namespace repacker
