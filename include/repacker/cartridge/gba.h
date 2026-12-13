#pragma once

#include "repacker/byte_buffer.h"
#include "repacker/log.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace repacker {

struct GbaHeader {
    std::string title;
    std::string game_code;
    std::string maker_code;
    std::uint8_t unit_code = 0;
    std::uint8_t device_type = 0;
    std::uint8_t software_version = 0;
    std::uint8_t complement_checksum = 0;
};

bool is_gba_image(const ByteBuffer& image);
GbaHeader parse_gba_header(const ByteBuffer& image);
std::uint8_t gba_complement_checksum(const ByteBuffer& rom);

void unpack_gba(const std::filesystem::path& image, const std::filesystem::path& output_dir,
                Progress* progress = nullptr);
void pack_gba(const std::filesystem::path& directory, const std::filesystem::path& output,
              Progress* progress = nullptr);

} // namespace repacker
