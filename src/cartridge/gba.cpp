#include "repacker/cartridge/gba.h"

#include "repacker/error.h"
#include "repacker/json.h"
#include "repacker/path_utils.h"

#include <cstdint>
#include <string>

namespace repacker {
namespace {

constexpr std::size_t kHeaderSize = 0xC0;

std::string trim_field(const ByteBuffer& image, std::size_t offset, std::size_t length) {
    std::string value;
    value.reserve(length);
    for (std::size_t i = 0; i < length; ++i) {
        const char c = static_cast<char>(image.at(offset + i));
        if (c == '\0' || static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) > 0x7E) break;
        value.push_back(c);
    }
    while (!value.empty() && (value.back() == ' ' || value.back() == '\0')) value.pop_back();
    return value;
}

void write_fixed(ByteBuffer& image, std::size_t offset, std::size_t length,
                 const std::string& value) {
    for (std::size_t i = 0; i < length; ++i) {
        image.set(offset + i, i < value.size() ? static_cast<std::uint8_t>(value[i]) : 0);
    }
}

std::uint8_t uint_field(const Json& json, const std::string& key, std::uint8_t fallback) {
    return json.contains(key) ? static_cast<std::uint8_t>(json.get_uint(key, fallback))
                              : fallback;
}

} // namespace

std::uint8_t gba_complement_checksum(const ByteBuffer& rom) {
    if (rom.size() < kHeaderSize) throw Error("Game Boy Advance ROM is truncated");
    std::uint8_t checksum = 0;
    for (std::size_t offset = 0xA0; offset <= 0xBC; ++offset) {
        checksum = static_cast<std::uint8_t>(checksum - rom.at(offset));
    }
    return static_cast<std::uint8_t>(checksum - 0x19);
}

bool is_gba_image(const ByteBuffer& image) {
    if (image.size() < kHeaderSize || image.at(0xB2) != 0x96) return false;
    return gba_complement_checksum(image) == image.at(0xBD);
}

GbaHeader parse_gba_header(const ByteBuffer& image) {
    if (image.size() < kHeaderSize) throw Error("Game Boy Advance ROM is truncated");
    GbaHeader header;
    header.title = trim_field(image, 0xA0, 12);
    header.game_code = trim_field(image, 0xAC, 4);
    header.maker_code = trim_field(image, 0xB0, 2);
    header.unit_code = image.at(0xB3);
    header.device_type = image.at(0xB4);
    header.software_version = image.at(0xBC);
    header.complement_checksum = image.at(0xBD);
    return header;
}

void unpack_gba(const fs::path& image_path, const fs::path& output_dir, Progress* progress) {
    const ByteBuffer image = ByteBuffer::read_file(image_path);
    if (image.size() < kHeaderSize) throw Error("Game Boy Advance ROM is truncated");
    const GbaHeader header = parse_gba_header(image);

    ensure_directory(output_dir);
    if (progress) progress->set_total(2);

    Json json = Json::object();
    json.set("format", "gba");
    json.set("console", "gba");
    json.set("title", header.title);
    json.set("game_code", header.game_code);
    json.set("maker_code", header.maker_code);
    json.set("unit_code", static_cast<std::uint64_t>(header.unit_code));
    json.set("device_type", static_cast<std::uint64_t>(header.device_type));
    json.set("software_version", static_cast<std::uint64_t>(header.software_version));
    json.set("complement_checksum", static_cast<std::uint64_t>(header.complement_checksum));
    json.set("size", static_cast<std::uint64_t>(image.size()));
    json.set("header_hex", image.hex(0, kHeaderSize));
    write_text_file(output_dir / "header.json", json.dump(2) + "\n");
    if (progress) progress->advance();

    image.write_file(output_dir / "rom.bin");
    if (progress) progress->advance();
    if (progress) progress->finish();
}

void pack_gba(const fs::path& directory, const fs::path& output, Progress* progress) {
    if (!fs::exists(directory / "header.json") || !fs::exists(directory / "rom.bin")) {
        throw Error("GBA pack input is missing header.json or rom.bin");
    }
    const Json metadata = Json::parse(read_text_file(directory / "header.json"));
    if (metadata.contains("format") && metadata.get_string("format") != "gba") {
        throw Error("header.json does not describe a Game Boy Advance ROM");
    }
    ByteBuffer rom = ByteBuffer::read_file(directory / "rom.bin");
    if (rom.size() < kHeaderSize) throw Error("GBA rom.bin is truncated");
    const GbaHeader base = parse_gba_header(rom);

    if (metadata.contains("title")) write_fixed(rom, 0xA0, 12, metadata.get_string("title"));
    if (metadata.contains("game_code")) write_fixed(rom, 0xAC, 4, metadata.get_string("game_code"));
    if (metadata.contains("maker_code")) write_fixed(rom, 0xB0, 2, metadata.get_string("maker_code"));
    rom.set(0xB3, uint_field(metadata, "unit_code", base.unit_code));
    rom.set(0xB4, uint_field(metadata, "device_type", base.device_type));
    rom.set(0xBC, uint_field(metadata, "software_version", base.software_version));
    rom.set(0xBD, gba_complement_checksum(rom));

    if (output.has_parent_path()) ensure_directory(output.parent_path());
    rom.write_file(output);
    if (progress) {
        progress->set_total(1);
        progress->advance();
        progress->finish();
    }
}

} // namespace repacker
