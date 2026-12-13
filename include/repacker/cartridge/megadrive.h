#pragma once

#include "repacker/byte_buffer.h"
#include "repacker/log.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace repacker {

struct MegaDriveHeader {
    std::string console_name;
    std::string copyright;
    std::string title_domestic;
    std::string title_overseas;
    std::string serial;
    std::string region;
    bool sram_present = false;
    std::uint8_t sram_type = 0;
    std::uint32_t sram_start = 0;
    std::uint32_t sram_end = 0;
    std::uint32_t rom_start = 0;
    std::uint32_t rom_end = 0;
    std::uint16_t checksum = 0;
};

bool is_megadrive_image(const ByteBuffer& image);
MegaDriveHeader parse_megadrive_header(const ByteBuffer& image);
std::uint16_t calculate_megadrive_checksum(const ByteBuffer& rom);

void unpack_megadrive(const std::filesystem::path& image,
                      const std::filesystem::path& output_dir, Progress* progress = nullptr);
void pack_megadrive(const std::filesystem::path& directory,
                    const std::filesystem::path& output, Progress* progress = nullptr);

} // namespace repacker
