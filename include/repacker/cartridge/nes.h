#pragma once

#include "repacker/byte_buffer.h"
#include "repacker/log.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>

namespace repacker {

struct NesHeader {
    std::array<std::uint8_t, 16> raw{};
    bool nes2 = false;
    std::uint16_t mapper = 0;
    std::uint8_t submapper = 0;
    bool mirroring_vertical = false;
    bool battery = false;
    bool trainer = false;
    bool four_screen = false;
    std::uint8_t console_type = 0;
    std::string tv_system = "ntsc";
    std::uint32_t prg_size = 0;
    std::uint32_t chr_size = 0;
    std::uint32_t prg_ram_size = 0;
    std::uint32_t prg_nvram_size = 0;
    std::uint32_t chr_ram_size = 0;
    std::uint32_t chr_nvram_size = 0;
    std::uint8_t prg_ram_shift = 0;
    std::uint8_t prg_nvram_shift = 0;
    std::uint8_t chr_ram_shift = 0;
    std::uint8_t chr_nvram_shift = 0;
    std::uint8_t misc_rom_count = 0;
    std::uint8_t default_expansion_device = 0;
};

bool is_ines_image(const ByteBuffer& image);
NesHeader parse_nes_header(const ByteBuffer& image);

void unpack_nes(const std::filesystem::path& image, const std::filesystem::path& output_dir,
                Progress* progress = nullptr);
void pack_nes(const std::filesystem::path& directory, const std::filesystem::path& output,
              Progress* progress = nullptr);

} // namespace repacker
