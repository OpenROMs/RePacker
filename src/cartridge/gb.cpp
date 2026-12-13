#include "repacker/cartridge/gb.h"

#include "repacker/error.h"
#include "repacker/json.h"
#include "repacker/path_utils.h"

#include <cstdint>
#include <string>

namespace repacker {
namespace {

constexpr std::size_t kHeaderStart = 0x100;
constexpr std::size_t kHeaderEnd = 0x150;

struct RomSizeEntry {
    std::uint8_t code;
    std::uint32_t size;
};

constexpr RomSizeEntry kRomSizes[] = {
    {0x00, 0x8000},   {0x01, 0x10000},  {0x02, 0x20000},  {0x03, 0x40000},
    {0x04, 0x80000},  {0x05, 0x100000}, {0x06, 0x200000}, {0x07, 0x400000},
    {0x08, 0x800000}, {0x52, 0x120000}, {0x53, 0x140000}, {0x54, 0x180000},
};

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

std::uint8_t gameboy_header_checksum(const ByteBuffer& rom) {
    if (rom.size() < kHeaderEnd) throw Error("Game Boy ROM is truncated");
    std::uint8_t checksum = 0;
    for (std::size_t offset = 0x134; offset <= 0x14C; ++offset) {
        checksum = static_cast<std::uint8_t>(checksum - rom.at(offset) - 1);
    }
    return checksum;
}

std::uint16_t gameboy_global_checksum(const ByteBuffer& rom) {
    std::uint32_t sum = 0;
    for (std::size_t offset = 0; offset < rom.size(); ++offset) {
        if (offset == 0x14E || offset == 0x14F) continue;
        sum += rom.at(offset);
    }
    return static_cast<std::uint16_t>(sum & 0xFFFFU);
}

std::uint8_t gameboy_rom_size_code(std::uint32_t size) {
    for (const RomSizeEntry& entry : kRomSizes) {
        if (entry.size == size) return entry.code;
    }
    throw Error("Game Boy ROM size is not representable in the header: " +
                std::to_string(size) + " bytes");
}

bool is_gameboy_image(const ByteBuffer& image) {
    if (image.size() < kHeaderEnd) return false;
    return gameboy_header_checksum(image) == image.at(0x14D);
}

GameBoyHeader parse_gameboy_header(const ByteBuffer& image) {
    if (image.size() < kHeaderEnd) throw Error("Game Boy ROM is truncated");
    GameBoyHeader header;
    header.title = trim_field(image, 0x134, 15);
    header.cgb_flag = image.at(0x143);
    header.new_licensee_code = trim_field(image, 0x144, 2);
    header.sgb_flag = image.at(0x146);
    header.cartridge_type = image.at(0x147);
    header.rom_size_code = image.at(0x148);
    header.ram_size_code = image.at(0x149);
    header.destination_code = image.at(0x14A);
    header.old_licensee_code = image.at(0x14B);
    header.mask_rom_version = image.at(0x14C);
    header.header_checksum = image.at(0x14D);
    header.global_checksum = image.read_u16be(0x14E);
    return header;
}

void unpack_gameboy(const fs::path& image_path, const fs::path& output_dir, Progress* progress) {
    const ByteBuffer image = ByteBuffer::read_file(image_path);
    if (image.size() < kHeaderEnd) throw Error("Game Boy ROM is truncated");
    const GameBoyHeader header = parse_gameboy_header(image);

    ensure_directory(output_dir);
    if (progress) progress->set_total(2);

    Json json = Json::object();
    json.set("format", "gb");
    json.set("console", "gb");
    json.set("title", header.title);
    json.set("cgb_flag", static_cast<std::uint64_t>(header.cgb_flag));
    json.set("sgb_flag", static_cast<std::uint64_t>(header.sgb_flag));
    json.set("cartridge_type", static_cast<std::uint64_t>(header.cartridge_type));
    json.set("rom_size_code", static_cast<std::uint64_t>(header.rom_size_code));
    json.set("ram_size_code", static_cast<std::uint64_t>(header.ram_size_code));
    json.set("destination_code", static_cast<std::uint64_t>(header.destination_code));
    json.set("old_licensee_code", static_cast<std::uint64_t>(header.old_licensee_code));
    json.set("new_licensee_code", header.new_licensee_code);
    json.set("mask_rom_version", static_cast<std::uint64_t>(header.mask_rom_version));
    json.set("header_checksum", static_cast<std::uint64_t>(header.header_checksum));
    json.set("global_checksum", static_cast<std::uint64_t>(header.global_checksum));
    json.set("size", static_cast<std::uint64_t>(image.size()));
    json.set("header_hex", image.hex(kHeaderStart, kHeaderEnd - kHeaderStart));
    write_text_file(output_dir / "header.json", json.dump(2) + "\n");
    if (progress) progress->advance();

    image.write_file(output_dir / "rom.bin");
    if (progress) progress->advance();
    if (progress) progress->finish();
}

void pack_gameboy(const fs::path& directory, const fs::path& output, Progress* progress) {
    if (!fs::exists(directory / "header.json") || !fs::exists(directory / "rom.bin")) {
        throw Error("Game Boy pack input is missing header.json or rom.bin");
    }
    const Json metadata = Json::parse(read_text_file(directory / "header.json"));
    if (metadata.contains("format") && metadata.get_string("format") != "gb") {
        throw Error("header.json does not describe a Game Boy ROM");
    }
    ByteBuffer rom = ByteBuffer::read_file(directory / "rom.bin");
    if (rom.size() < kHeaderEnd) throw Error("Game Boy rom.bin is truncated");
    const GameBoyHeader base = parse_gameboy_header(rom);

    if (metadata.contains("title")) {
        write_fixed(rom, 0x134, 15, metadata.get_string("title"));
    }
    rom.set(0x143, uint_field(metadata, "cgb_flag", base.cgb_flag));
    if (metadata.contains("new_licensee_code")) {
        write_fixed(rom, 0x144, 2, metadata.get_string("new_licensee_code"));
    }
    rom.set(0x146, uint_field(metadata, "sgb_flag", base.sgb_flag));
    rom.set(0x147, uint_field(metadata, "cartridge_type", base.cartridge_type));
    rom.set(0x148, gameboy_rom_size_code(static_cast<std::uint32_t>(rom.size())));
    rom.set(0x149, uint_field(metadata, "ram_size_code", base.ram_size_code));
    rom.set(0x14A, uint_field(metadata, "destination_code", base.destination_code));
    rom.set(0x14B, uint_field(metadata, "old_licensee_code", base.old_licensee_code));
    rom.set(0x14C, uint_field(metadata, "mask_rom_version", base.mask_rom_version));
    rom.set(0x14D, gameboy_header_checksum(rom));
    rom.write_u16be(0x14E, gameboy_global_checksum(rom));

    if (output.has_parent_path()) ensure_directory(output.parent_path());
    rom.write_file(output);
    if (progress) {
        progress->set_total(1);
        progress->advance();
        progress->finish();
    }
}

} // namespace repacker
