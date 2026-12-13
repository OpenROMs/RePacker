#pragma once

#include "repacker/byte_buffer.h"
#include "repacker/log.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace repacker {

struct GameBoyHeader {
    std::string title;
    std::uint8_t cgb_flag = 0;
    std::uint8_t sgb_flag = 0;
    std::uint8_t cartridge_type = 0;
    std::uint8_t rom_size_code = 0;
    std::uint8_t ram_size_code = 0;
    std::uint8_t destination_code = 0;
    std::uint8_t old_licensee_code = 0;
    std::string new_licensee_code;
    std::uint8_t mask_rom_version = 0;
    std::uint8_t header_checksum = 0;
    std::uint16_t global_checksum = 0;
};

bool is_gameboy_image(const ByteBuffer& image);
GameBoyHeader parse_gameboy_header(const ByteBuffer& image);
std::uint8_t gameboy_header_checksum(const ByteBuffer& rom);
std::uint16_t gameboy_global_checksum(const ByteBuffer& rom);
std::uint8_t gameboy_rom_size_code(std::uint32_t size);

void unpack_gameboy(const std::filesystem::path& image,
                    const std::filesystem::path& output_dir, Progress* progress = nullptr);
void pack_gameboy(const std::filesystem::path& directory, const std::filesystem::path& output,
                  Progress* progress = nullptr);

} // namespace repacker
