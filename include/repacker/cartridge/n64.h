#pragma once

#include "repacker/byte_buffer.h"
#include "repacker/log.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>

namespace repacker {

enum class N64Cic { Cic6101, Cic6102, Cic6103, Cic6105, Cic6106 };

struct N64Header {
    std::array<std::uint8_t, 0x40> raw{};
    std::uint32_t clock_rate = 0;
    std::uint32_t entry_point = 0;
    std::uint32_t release = 0;
    std::uint32_t crc1 = 0;
    std::uint32_t crc2 = 0;
    std::string name;
    std::string manufacturer_id;
    std::string cartridge_id;
    std::uint8_t country_code = 0;
    std::uint8_t version = 0;
};

struct N64Checksum {
    std::uint32_t crc1 = 0;
    std::uint32_t crc2 = 0;
};

bool is_n64_image(const ByteBuffer& image);
std::string detect_n64_byte_order(const ByteBuffer& image);
ByteBuffer normalize_n64_to_z64(const ByteBuffer& image);
ByteBuffer convert_n64_from_z64(const ByteBuffer& image, const std::string& byte_order);

N64Header parse_n64_header(const ByteBuffer& canonical);
N64Cic detect_n64_cic(const ByteBuffer& canonical);
N64Checksum calculate_n64_crc(const ByteBuffer& canonical, N64Cic cic);
std::string n64_cic_name(N64Cic cic);
N64Cic n64_cic_from_string(const std::string& value);

void unpack_n64(const std::filesystem::path& image, const std::filesystem::path& output_dir,
                Progress* progress = nullptr);
void pack_n64(const std::filesystem::path& directory, const std::filesystem::path& output,
              const std::string& byte_order = "", Progress* progress = nullptr);

} // namespace repacker
