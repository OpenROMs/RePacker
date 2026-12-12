#pragma once

#include "repacker/byte_buffer.h"
#include "repacker/log.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>

namespace repacker {

struct NdsHeader {
    std::array<std::uint8_t, 0x200> raw{};
    std::string title;
    std::string game_code;
    std::string maker_code;
    std::uint8_t unit_code = 0;
    std::uint8_t encryption_seed = 0;
    std::uint8_t device_capacity = 0;
    std::uint8_t rom_version = 0;
    std::uint8_t autostart = 0;

    std::uint32_t arm9_offset = 0;
    std::uint32_t arm9_entry = 0;
    std::uint32_t arm9_ram = 0;
    std::uint32_t arm9_size = 0;
    std::uint32_t arm7_offset = 0;
    std::uint32_t arm7_entry = 0;
    std::uint32_t arm7_ram = 0;
    std::uint32_t arm7_size = 0;

    std::uint32_t fnt_offset = 0;
    std::uint32_t fnt_size = 0;
    std::uint32_t fat_offset = 0;
    std::uint32_t fat_size = 0;
    std::uint32_t arm9_overlay_offset = 0;
    std::uint32_t arm9_overlay_size = 0;
    std::uint32_t arm7_overlay_offset = 0;
    std::uint32_t arm7_overlay_size = 0;
    std::uint32_t banner_offset = 0;
    std::uint16_t secure_area_crc = 0;
    std::uint32_t total_used_rom_size = 0;
    std::uint32_t rom_header_size = 0;
    std::uint16_t logo_crc = 0;
    std::uint16_t header_crc = 0;
};

bool is_nds_image(const ByteBuffer& image);
NdsHeader parse_nds_header(const ByteBuffer& image);

std::uint16_t nds_header_crc(const ByteBuffer& header);
std::uint16_t nds_logo_crc(const ByteBuffer& header);

void unpack_nds(const std::filesystem::path& image, const std::filesystem::path& output_dir,
                Progress* progress = nullptr);
void pack_nds(const std::filesystem::path& directory, const std::filesystem::path& output,
              Progress* progress = nullptr);

} // namespace repacker
