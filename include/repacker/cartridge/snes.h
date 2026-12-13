#pragma once

#include "repacker/byte_buffer.h"
#include "repacker/log.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace repacker {

enum class SnesMapping { LoROM, HiROM, ExLoROM, ExHiROM };

struct SnesHeader {
    SnesMapping mapping = SnesMapping::LoROM;
    std::uint32_t header_offset = 0;
    bool copier_header = false;
    std::string title;
    std::uint8_t map_mode = 0;
    std::uint8_t cartridge_type = 0;
    std::uint8_t rom_size_code = 0;
    std::uint8_t ram_size_code = 0;
    std::uint8_t country_code = 0;
    std::uint8_t licensee_code = 0;
    std::uint8_t version = 0;
    std::uint16_t checksum = 0;
    std::uint16_t checksum_complement = 0;
};

std::string snes_mapping_name(SnesMapping mapping);
SnesMapping snes_mapping_from_string(const std::string& value);
std::uint32_t snes_header_offset(SnesMapping mapping);
bool is_snes_image(const ByteBuffer& image);
SnesHeader detect_snes_header(const ByteBuffer& image);
std::uint16_t calculate_snes_checksum(const ByteBuffer& rom, std::uint32_t header_offset);
std::uint8_t snes_rom_size_code(std::uint32_t size);

void unpack_snes(const std::filesystem::path& image, const std::filesystem::path& output_dir,
                 Progress* progress = nullptr);
void pack_snes(const std::filesystem::path& directory, const std::filesystem::path& output,
               Progress* progress = nullptr);

} // namespace repacker
