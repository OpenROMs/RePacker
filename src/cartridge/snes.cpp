#include "repacker/cartridge/snes.h"

#include "repacker/error.h"
#include "repacker/json.h"
#include "repacker/path_utils.h"

#include <array>
#include <cstdint>
#include <string>

namespace repacker {
namespace {

constexpr std::uint32_t kCopierHeaderSize = 512;
constexpr std::array<std::uint32_t, 4> kHeaderOffsets = {0x7F00, 0xFF00, 0x407F00,
                                                         0x40FF00};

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

void write_padded(ByteBuffer& image, std::size_t offset, std::size_t length,
                  const std::string& value) {
    for (std::size_t i = 0; i < length; ++i) {
        image.set(offset + i, i < value.size() ? static_cast<std::uint8_t>(value[i]) : 0x20);
    }
}

bool valid_map_mode(std::uint8_t value) {
    switch (value) {
    case 0x20:
    case 0x21:
    case 0x22:
    case 0x23:
    case 0x25:
    case 0x30:
    case 0x31:
    case 0x32:
    case 0x33:
    case 0x35:
    case 0x3A:
        return true;
    default:
        return false;
    }
}

bool valid_rom_type(std::uint8_t value) {
    if (value < 3) return true;
    const std::uint8_t high = value >> 4;
    if (high != 0x0 && high != 0x1 && high != 0x2 && high != 0x3 && high != 0x4 &&
        high != 0x5 && high != 0xE && high != 0xF) {
        return false;
    }
    const std::uint8_t low = value & 0x0F;
    return low == 3 || low == 4 || low == 5 || low == 6 || low == 9;
}

bool valid_header_at(const ByteBuffer& rom, std::uint32_t base) {
    if (static_cast<std::uint64_t>(base) + 0xE0 > rom.size()) return false;
    const std::uint8_t map_mode = rom.at(base + 0xD5);
    const std::uint8_t rom_type = rom.at(base + 0xD6);
    const std::uint8_t rom_size = rom.at(base + 0xD7);
    const std::uint8_t ram_size = rom.at(base + 0xD8);
    const std::uint8_t country = rom.at(base + 0xD9);
    return valid_map_mode(map_mode) && valid_rom_type(rom_type) && rom_size > 6 &&
           rom_size < 0x0E && ram_size < 8 && country < 0x15;
}

SnesMapping mapping_for_index(std::size_t index) {
    switch (index) {
    case 0: return SnesMapping::LoROM;
    case 1: return SnesMapping::HiROM;
    case 2: return SnesMapping::ExLoROM;
    default: return SnesMapping::ExHiROM;
    }
}

std::uint8_t uint_field(const Json& json, const std::string& key, std::uint8_t fallback) {
    return json.contains(key) ? static_cast<std::uint8_t>(json.get_uint(key, fallback))
                              : fallback;
}

} // namespace

std::string snes_mapping_name(SnesMapping mapping) {
    switch (mapping) {
    case SnesMapping::LoROM: return "lorom";
    case SnesMapping::HiROM: return "hirom";
    case SnesMapping::ExLoROM: return "exlorom";
    case SnesMapping::ExHiROM: return "exhirom";
    }
    return "lorom";
}

SnesMapping snes_mapping_from_string(const std::string& value) {
    const std::string text = lowercase(value);
    if (text == "lorom" || text == "lo") return SnesMapping::LoROM;
    if (text == "hirom" || text == "hi") return SnesMapping::HiROM;
    if (text == "exlorom" || text == "ex-lo") return SnesMapping::ExLoROM;
    if (text == "exhirom" || text == "ex-hi") return SnesMapping::ExHiROM;
    throw Error("Unknown SNES mapping: " + value);
}

std::uint32_t snes_header_offset(SnesMapping mapping) {
    switch (mapping) {
    case SnesMapping::LoROM: return kHeaderOffsets[0];
    case SnesMapping::HiROM: return kHeaderOffsets[1];
    case SnesMapping::ExLoROM: return kHeaderOffsets[2];
    case SnesMapping::ExHiROM: return kHeaderOffsets[3];
    }
    return kHeaderOffsets[0];
}

bool is_snes_image(const ByteBuffer& image) {
    try {
        detect_snes_header(image);
        return true;
    } catch (const Error&) {
        return false;
    }
}

SnesHeader detect_snes_header(const ByteBuffer& image) {
    const bool copier_header = image.size() % 1024 == kCopierHeaderSize;
    const ByteBuffer rom =
        copier_header ? image.slice(kCopierHeaderSize, image.size() - kCopierHeaderSize) : image;

    for (std::size_t index = 0; index < kHeaderOffsets.size(); ++index) {
        const std::uint32_t base = kHeaderOffsets[index];
        if (!valid_header_at(rom, base)) continue;
        const std::uint8_t map_mode = rom.at(base + 0xD5);
        if ((map_mode == 0x25 || map_mode == 0x35) && index < 2) {
            const std::size_t mapped_index = map_mode >> 4;
            const std::uint32_t mapped_base = kHeaderOffsets[mapped_index];
            if (valid_header_at(rom, mapped_base)) {
                SnesHeader header;
                header.mapping = mapping_for_index(mapped_index);
                header.header_offset = mapped_base;
                header.copier_header = copier_header;
                header.title = trim_field(rom, mapped_base + 0xC0, 21);
                header.map_mode = rom.at(mapped_base + 0xD5);
                header.cartridge_type = rom.at(mapped_base + 0xD6);
                header.rom_size_code = rom.at(mapped_base + 0xD7);
                header.ram_size_code = rom.at(mapped_base + 0xD8);
                header.country_code = rom.at(mapped_base + 0xD9);
                header.licensee_code = rom.at(mapped_base + 0xDA);
                header.version = rom.at(mapped_base + 0xDB);
                header.checksum_complement = rom.read_u16le(mapped_base + 0xDC);
                header.checksum = rom.read_u16le(mapped_base + 0xDE);
                return header;
            }
        }
        SnesHeader header;
        header.mapping = mapping_for_index(index);
        header.header_offset = base;
        header.copier_header = copier_header;
        header.title = trim_field(rom, base + 0xC0, 21);
        header.map_mode = rom.at(base + 0xD5);
        header.cartridge_type = rom.at(base + 0xD6);
        header.rom_size_code = rom.at(base + 0xD7);
        header.ram_size_code = rom.at(base + 0xD8);
        header.country_code = rom.at(base + 0xD9);
        header.licensee_code = rom.at(base + 0xDA);
        header.version = rom.at(base + 0xDB);
        header.checksum_complement = rom.read_u16le(base + 0xDC);
        header.checksum = rom.read_u16le(base + 0xDE);
        return header;
    }
    throw Error("No valid SNES header found (LoROM, HiROM, Ex-LoROM or Ex-HiROM)");
}

std::uint16_t calculate_snes_checksum(const ByteBuffer& rom, std::uint32_t header_offset) {
    if (static_cast<std::uint64_t>(header_offset) + 0xE0 > rom.size()) {
        throw Error("SNES header is outside the ROM");
    }
    std::uint32_t sum = 0;
    for (std::size_t i = 0; i < rom.size(); ++i) sum += rom.at(i);
    for (std::uint32_t i = 0; i < 4; ++i) sum -= rom.at(header_offset + 0xDC + i);
    sum += 0x01FE;
    return static_cast<std::uint16_t>(sum & 0xFFFFU);
}

std::uint8_t snes_rom_size_code(std::uint32_t size) {
    for (std::uint8_t code = 7; code <= 13; ++code) {
        const std::uint32_t target = std::uint32_t(1) << (code + 10);
        if (size <= target) return code;
    }
    throw Error("SNES ROM is larger than 8 MiB");
}

void unpack_snes(const fs::path& image_path, const fs::path& output_dir, Progress* progress) {
    const ByteBuffer image = ByteBuffer::read_file(image_path);
    const SnesHeader header = detect_snes_header(image);
    const std::uint32_t copier = header.copier_header ? kCopierHeaderSize : 0;
    const ByteBuffer rom = image.slice(copier, image.size() - copier);

    ensure_directory(output_dir);
    if (progress) progress->set_total(3);

    Json json = Json::object();
    json.set("format", "snes");
    json.set("console", "snes");
    json.set("mapping", snes_mapping_name(header.mapping));
    json.set("header_offset", static_cast<std::uint64_t>(header.header_offset));
    json.set("copier_header", header.copier_header);
    json.set("title", header.title);
    json.set("map_mode", static_cast<std::uint64_t>(header.map_mode));
    json.set("cartridge_type", static_cast<std::uint64_t>(header.cartridge_type));
    json.set("rom_size_code", static_cast<std::uint64_t>(header.rom_size_code));
    json.set("ram_size_code", static_cast<std::uint64_t>(header.ram_size_code));
    json.set("country_code", static_cast<std::uint64_t>(header.country_code));
    json.set("licensee_code", static_cast<std::uint64_t>(header.licensee_code));
    json.set("version", static_cast<std::uint64_t>(header.version));
    json.set("checksum", static_cast<std::uint64_t>(header.checksum));
    json.set("checksum_complement", static_cast<std::uint64_t>(header.checksum_complement));
    json.set("size", static_cast<std::uint64_t>(rom.size()));
    json.set("header_hex", rom.hex(header.header_offset, 0x20));
    write_text_file(output_dir / "header.json", json.dump(2) + "\n");
    if (progress) progress->advance();

    rom.write_file(output_dir / "rom.bin");
    if (progress) progress->advance();
    if (header.copier_header) {
        image.slice(0, kCopierHeaderSize).write_file(output_dir / "copier_header.bin");
    }
    if (progress) progress->advance();
    if (progress) progress->finish();
}

void pack_snes(const fs::path& directory, const fs::path& output, Progress* progress) {
    if (!fs::exists(directory / "header.json") || !fs::exists(directory / "rom.bin")) {
        throw Error("SNES pack input is missing header.json or rom.bin");
    }
    const Json metadata = Json::parse(read_text_file(directory / "header.json"));
    if (metadata.contains("format") && metadata.get_string("format") != "snes") {
        throw Error("header.json does not describe a SNES ROM");
    }
    ByteBuffer rom = ByteBuffer::read_file(directory / "rom.bin");

    SnesMapping mapping = SnesMapping::LoROM;
    if (metadata.contains("mapping")) {
        mapping = snes_mapping_from_string(metadata.get_string("mapping"));
    } else {
        mapping = detect_snes_header(rom).mapping;
    }
    const std::uint32_t header_offset = snes_header_offset(mapping);
    if (static_cast<std::uint64_t>(header_offset) + 0xE0 > rom.size()) {
        throw Error("SNES header offset is outside rom.bin");
    }
    const std::uint8_t base_map = rom.at(header_offset + 0xD5);
    const std::uint8_t base_type = rom.at(header_offset + 0xD6);
    const std::uint8_t base_ram = rom.at(header_offset + 0xD8);
    const std::uint8_t base_country = rom.at(header_offset + 0xD9);
    const std::uint8_t base_licensee = rom.at(header_offset + 0xDA);
    const std::uint8_t base_version = rom.at(header_offset + 0xDB);

    if (metadata.contains("title")) {
        write_padded(rom, header_offset + 0xC0, 21, metadata.get_string("title"));
    }
    rom.set(header_offset + 0xD5, uint_field(metadata, "map_mode", base_map));
    rom.set(header_offset + 0xD6, uint_field(metadata, "cartridge_type", base_type));
    rom.set(header_offset + 0xD8, uint_field(metadata, "ram_size_code", base_ram));
    rom.set(header_offset + 0xD9, uint_field(metadata, "country_code", base_country));
    rom.set(header_offset + 0xDA, uint_field(metadata, "licensee_code", base_licensee));
    rom.set(header_offset + 0xDB, uint_field(metadata, "version", base_version));

    const std::uint8_t size_code = snes_rom_size_code(static_cast<std::uint32_t>(rom.size()));
    const std::uint32_t target_size = std::uint32_t(1) << (size_code + 10);
    if (rom.size() < target_size) rom.resize(target_size, 0);
    rom.set(header_offset + 0xD7, size_code);

    const std::uint16_t checksum = calculate_snes_checksum(rom, header_offset);
    const std::uint16_t complement = static_cast<std::uint16_t>(~checksum);
    rom.write_u16le(header_offset + 0xDC, complement);
    rom.write_u16le(header_offset + 0xDE, checksum);

    ByteBuffer result;
    if (fs::exists(directory / "copier_header.bin")) {
        const ByteBuffer copier = ByteBuffer::read_file(directory / "copier_header.bin");
        if (copier.size() != kCopierHeaderSize) {
            throw Error("copier_header.bin must be exactly 512 bytes");
        }
        result.append(copier);
    }
    result.append(rom);
    if (output.has_parent_path()) ensure_directory(output.parent_path());
    result.write_file(output);
    if (progress) {
        progress->set_total(1);
        progress->advance();
        progress->finish();
    }
}

} // namespace repacker
