#include "repacker/cartridge/megadrive.h"

#include "repacker/error.h"
#include "repacker/json.h"
#include "repacker/path_utils.h"

#include <cstdint>
#include <string>

namespace repacker {
namespace {

constexpr std::size_t kHeaderStart = 0x100;
constexpr std::size_t kRomDataStart = 0x200;

std::string trim_field(const ByteBuffer& image, std::size_t offset, std::size_t length) {
    std::string value;
    value.reserve(length);
    for (std::size_t i = 0; i < length; ++i) {
        const char c = static_cast<char>(image.at(offset + i));
        if (c == '\0') break;
        value.push_back(c);
    }
    while (!value.empty() && (value.back() == ' ' || value.back() == '\0')) value.pop_back();
    return value;
}

void write_padded(ByteBuffer& image, std::size_t offset, std::size_t length,
                  const std::string& value) {
    for (std::size_t i = 0; i < length; ++i) {
        image.set(offset + i, i < value.size() ? static_cast<std::uint8_t>(value[i]) : 0x20);
    }
}

std::uint32_t uint_field(const Json& json, const std::string& key, std::uint32_t fallback) {
    return json.contains(key) ? static_cast<std::uint32_t>(json.get_uint(key, fallback))
                              : fallback;
}

} // namespace

bool is_megadrive_image(const ByteBuffer& image) {
    return image.size() >= kRomDataStart && image.starts_with(kHeaderStart, "SEGA");
}

MegaDriveHeader parse_megadrive_header(const ByteBuffer& image) {
    if (!is_megadrive_image(image)) throw Error("Not a Sega Mega Drive / Genesis ROM");
    MegaDriveHeader header;
    header.console_name = trim_field(image, 0x100, 16);
    header.copyright = trim_field(image, 0x110, 16);
    header.title_domestic = trim_field(image, 0x120, 48);
    header.title_overseas = trim_field(image, 0x150, 48);
    header.serial = trim_field(image, 0x180, 14);
    header.region = trim_field(image, 0x1F0, 16);
    header.sram_present = image.at(0x1B0) == 'R' && image.at(0x1B1) == 'A';
    header.sram_type = image.at(0x1B2);
    header.sram_start = image.read_u32be(0x1B4);
    header.sram_end = image.read_u32be(0x1B8);
    header.rom_start = image.read_u32be(0x1A0);
    header.rom_end = image.read_u32be(0x1A4);
    header.checksum = image.read_u16be(0x18E);
    return header;
}

std::uint16_t calculate_megadrive_checksum(const ByteBuffer& rom) {
    std::uint32_t sum = 0;
    std::size_t offset = kRomDataStart;
    for (; offset + 1 < rom.size(); offset += 2) {
        sum += rom.read_u16be(offset);
    }
    if (offset < rom.size()) sum += static_cast<std::uint16_t>(rom.at(offset)) << 8;
    return static_cast<std::uint16_t>(sum & 0xFFFFU);
}

void unpack_megadrive(const fs::path& image_path, const fs::path& output_dir,
                      Progress* progress) {
    const ByteBuffer image = ByteBuffer::read_file(image_path);
    const MegaDriveHeader header = parse_megadrive_header(image);

    ensure_directory(output_dir);
    if (progress) progress->set_total(2);

    Json json = Json::object();
    json.set("format", "megadrive");
    json.set("console", "megadrive");
    json.set("console_name", header.console_name);
    json.set("copyright", header.copyright);
    json.set("title_domestic", header.title_domestic);
    json.set("title_overseas", header.title_overseas);
    json.set("serial", header.serial);
    json.set("region", header.region);
    Json sram = Json::object();
    sram.set("present", header.sram_present);
    sram.set("type", static_cast<std::uint64_t>(header.sram_type));
    sram.set("start", static_cast<std::uint64_t>(header.sram_start));
    sram.set("end", static_cast<std::uint64_t>(header.sram_end));
    json.set("sram", std::move(sram));
    json.set("rom_start", static_cast<std::uint64_t>(header.rom_start));
    json.set("rom_end", static_cast<std::uint64_t>(header.rom_end));
    json.set("checksum", static_cast<std::uint64_t>(header.checksum));
    json.set("size", static_cast<std::uint64_t>(image.size()));
    write_text_file(output_dir / "header.json", json.dump(2) + "\n");
    if (progress) progress->advance();

    image.write_file(output_dir / "rom.bin");
    if (progress) progress->advance();
    if (progress) progress->finish();
}

void pack_megadrive(const fs::path& directory, const fs::path& output, Progress* progress) {
    if (!fs::exists(directory / "header.json") || !fs::exists(directory / "rom.bin")) {
        throw Error("Mega Drive pack input is missing header.json or rom.bin");
    }
    const Json metadata = Json::parse(read_text_file(directory / "header.json"));
    if (metadata.contains("format") && metadata.get_string("format") != "megadrive") {
        throw Error("header.json does not describe a Sega Mega Drive / Genesis ROM");
    }

    ByteBuffer rom = ByteBuffer::read_file(directory / "rom.bin");
    if (rom.size() < kRomDataStart) {
        throw Error("Mega Drive rom.bin must be at least 0x200 bytes");
    }
    if (rom.size() % 2 != 0) rom.append(static_cast<std::uint8_t>(0));

    if (metadata.contains("console_name")) {
        write_padded(rom, 0x100, 16, metadata.get_string("console_name"));
    }
    if (metadata.contains("copyright")) {
        write_padded(rom, 0x110, 16, metadata.get_string("copyright"));
    }
    if (metadata.contains("title_domestic")) {
        write_padded(rom, 0x120, 48, metadata.get_string("title_domestic"));
    }
    if (metadata.contains("title_overseas")) {
        write_padded(rom, 0x150, 48, metadata.get_string("title_overseas"));
    }
    if (metadata.contains("serial")) {
        write_padded(rom, 0x180, 14, metadata.get_string("serial"));
    }
    if (metadata.contains("region")) {
        write_padded(rom, 0x1F0, 16, metadata.get_string("region"));
    }
    if (metadata.contains("sram")) {
        const Json& sram = metadata["sram"];
        const bool present = sram.get_bool("present", false);
        rom.set(0x1B0, present ? 'R' : ' ');
        rom.set(0x1B1, present ? 'A' : ' ');
        if (sram.contains("type")) {
            rom.set(0x1B2, static_cast<std::uint8_t>(sram.get_uint("type", 0)));
            rom.set(0x1B3, 0);
        }
        if (sram.contains("start")) {
            rom.write_u32be(0x1B4, static_cast<std::uint32_t>(sram.get_uint("start", 0)));
        }
        if (sram.contains("end")) {
            rom.write_u32be(0x1B8, static_cast<std::uint32_t>(sram.get_uint("end", 0)));
        }
    }
    if (metadata.contains("rom_start")) {
        rom.write_u32be(0x1A0, uint_field(metadata, "rom_start", 0));
    }
    if (rom.size() > 0xFFFFFFFFULL) throw Error("Mega Drive ROM is too large");
    rom.write_u32be(0x1A4, static_cast<std::uint32_t>(rom.size() - 1));
    rom.write_u16be(0x18E, calculate_megadrive_checksum(rom));

    if (output.has_parent_path()) ensure_directory(output.parent_path());
    rom.write_file(output);
    if (progress) {
        progress->set_total(1);
        progress->advance();
        progress->finish();
    }
}

} // namespace repacker
