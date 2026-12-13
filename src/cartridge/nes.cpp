#include "repacker/cartridge/nes.h"

#include "repacker/error.h"
#include "repacker/json.h"
#include "repacker/path_utils.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace repacker {
namespace {

constexpr std::uint32_t kPrgUnit = 16 * 1024;
constexpr std::uint32_t kChrUnit = 8 * 1024;
constexpr std::uint32_t kTrainerSize = 512;

std::uint32_t decode_size(std::uint8_t lsb, std::uint8_t msb_nibble, std::uint32_t unit) {
    if (msb_nibble == 0x0F) {
        const std::uint32_t exponent = (lsb >> 2) & 0x3F;
        const std::uint32_t multiplier = (lsb & 0x03) * 2 + 1;
        const std::uint64_t value = (std::uint64_t(1) << exponent) * multiplier;
        if (value > std::numeric_limits<std::uint32_t>::max()) {
            throw Error("NES ROM size is too large");
        }
        return static_cast<std::uint32_t>(value);
    }
    const std::uint64_t value =
        (static_cast<std::uint64_t>((msb_nibble << 8) | lsb)) * unit;
    if (value > std::numeric_limits<std::uint32_t>::max()) {
        throw Error("NES ROM size is too large");
    }
    return static_cast<std::uint32_t>(value);
}

struct EncodedSize {
    std::uint8_t lsb = 0;
    std::uint8_t msb_nibble = 0;
};

EncodedSize encode_size(std::uint32_t size, std::uint32_t unit, bool allow_exponent,
                        std::uint32_t max_units) {
    if (size % unit == 0) {
        const std::uint32_t units = size / unit;
        if (units <= max_units) {
            return {static_cast<std::uint8_t>(units & 0xFF),
                    static_cast<std::uint8_t>((units >> 8) & 0x0F)};
        }
    }
    if (allow_exponent) {
        for (std::uint32_t exponent = 0; exponent <= 31; ++exponent) {
            for (std::uint32_t multiplier = 0; multiplier < 4; ++multiplier) {
                const std::uint64_t value =
                    (std::uint64_t(1) << exponent) * (multiplier * 2 + 1);
                if (value == size) {
                    return {static_cast<std::uint8_t>((exponent << 2) | multiplier), 0x0F};
                }
            }
        }
    }
    throw Error("NES ROM size cannot be represented in the selected header format: " +
                std::to_string(size) + " bytes");
}

std::uint32_t shift_size(std::uint8_t shift) {
    if (shift == 0) return 0;
    if (shift > 15) throw Error("NES RAM shift is out of range");
    return static_cast<std::uint32_t>(64ULL << shift);
}

std::uint8_t shift_for_size(std::uint32_t size, const std::string& field) {
    if (size == 0) return 0;
    for (std::uint8_t shift = 1; shift <= 15; ++shift) {
        if ((std::uint32_t(64) << shift) == size) return shift;
    }
    throw Error("NES " + field + " size must be 64 << shift: " + std::to_string(size));
}

std::string tv_from_byte(std::uint8_t value) {
    switch (value & 0x03) {
    case 0: return "ntsc";
    case 1: return "pal";
    case 2: return "multiple";
    case 3: return "dendy";
    }
    return "ntsc";
}

std::uint8_t tv_code(const std::string& value) {
    const std::string text = lowercase(value);
    if (text == "ntsc") return 0;
    if (text == "pal") return 1;
    if (text == "multiple" || text == "multi") return 2;
    if (text == "dendy") return 3;
    throw Error("Unknown NES TV system: " + value);
}

std::uint32_t uint_field(const Json& json, const std::string& key, std::uint32_t fallback) {
    return json.contains(key) ? static_cast<std::uint32_t>(json.get_uint(key, fallback))
                              : fallback;
}

bool bool_field(const Json& json, const std::string& key, bool fallback) {
    return json.contains(key) ? json.get_bool(key, fallback) : fallback;
}

std::string string_field(const Json& json, const std::string& key, const std::string& fallback) {
    return json.contains(key) ? json.get_string(key, fallback) : fallback;
}

} // namespace

bool is_ines_image(const ByteBuffer& image) {
    return image.size() >= 16 && image.starts_with("NES\x1A");
}

NesHeader parse_nes_header(const ByteBuffer& image) {
    if (!is_ines_image(image)) throw Error("Not an iNES/NES 2.0 ROM");
    NesHeader header;
    for (std::size_t i = 0; i < header.raw.size(); ++i) header.raw[i] = image.at(i);
    header.nes2 = (header.raw[7] & 0x0C) == 0x08;
    header.mapper = static_cast<std::uint16_t>((header.raw[7] & 0xF0) | (header.raw[6] >> 4));
    if (header.nes2) {
        header.mapper = static_cast<std::uint16_t>(
            header.mapper | ((header.raw[8] & 0x0F) << 8));
        header.submapper = static_cast<std::uint8_t>(header.raw[8] >> 4);
    }
    header.mirroring_vertical = (header.raw[6] & 0x01) != 0;
    header.battery = (header.raw[6] & 0x02) != 0;
    header.trainer = (header.raw[6] & 0x04) != 0;
    header.four_screen = (header.raw[6] & 0x08) != 0;
    header.console_type = static_cast<std::uint8_t>(header.raw[7] & 0x03);
    header.prg_size = decode_size(header.raw[4], header.nes2 ? (header.raw[9] & 0x0F) : 0,
                                  kPrgUnit);
    header.chr_size = decode_size(header.raw[5], header.nes2 ? (header.raw[9] >> 4) : 0,
                                  kChrUnit);
    if (header.nes2) {
        header.prg_ram_shift = header.raw[10] & 0x0F;
        header.prg_nvram_shift = header.raw[10] >> 4;
        header.chr_ram_shift = header.raw[11] & 0x0F;
        header.chr_nvram_shift = header.raw[11] >> 4;
        header.prg_ram_size = shift_size(header.prg_ram_shift);
        header.prg_nvram_size = shift_size(header.prg_nvram_shift);
        header.chr_ram_size = shift_size(header.chr_ram_shift);
        header.chr_nvram_size = shift_size(header.chr_nvram_shift);
        header.tv_system = tv_from_byte(header.raw[12]);
        header.misc_rom_count = header.raw[14] & 0x03;
    } else {
        header.prg_ram_size = static_cast<std::uint32_t>(header.raw[8]) * 8192;
        header.tv_system = (header.raw[9] & 0x01) != 0 ? "pal" : "ntsc";
    }
    header.default_expansion_device = header.raw[15];
    return header;
}

void unpack_nes(const fs::path& image_path, const fs::path& output_dir, Progress* progress) {
    const ByteBuffer image = ByteBuffer::read_file(image_path);
    const NesHeader header = parse_nes_header(image);
    const std::size_t trainer_size = header.trainer ? kTrainerSize : 0;
    const std::uint64_t payload = 16ULL + trainer_size + header.prg_size + header.chr_size;
    if (payload > image.size()) throw Error("NES ROM is truncated");
    const std::size_t misc_size = image.size() - static_cast<std::size_t>(payload);

    ensure_directory(output_dir);
    if (progress) progress->set_total(4);

    Json json = Json::object();
    json.set("format", "nes");
    json.set("console", "nes");
    json.set("ines_version", static_cast<std::int64_t>(header.nes2 ? 2 : 1));
    json.set("mapper", static_cast<std::uint64_t>(header.mapper));
    json.set("submapper", static_cast<std::uint64_t>(header.submapper));
    json.set("mirroring", header.mirroring_vertical ? "vertical" : "horizontal");
    json.set("battery", header.battery);
    json.set("trainer", header.trainer);
    json.set("four_screen", header.four_screen);
    json.set("console_type", static_cast<std::uint64_t>(header.console_type));
    json.set("tv_system", header.tv_system);
    json.set("prg_size", static_cast<std::uint64_t>(header.prg_size));
    json.set("chr_size", static_cast<std::uint64_t>(header.chr_size));
    json.set("prg_ram_size", static_cast<std::uint64_t>(header.prg_ram_size));
    json.set("prg_nvram_size", static_cast<std::uint64_t>(header.prg_nvram_size));
    json.set("chr_ram_size", static_cast<std::uint64_t>(header.chr_ram_size));
    json.set("chr_nvram_size", static_cast<std::uint64_t>(header.chr_nvram_size));
    json.set("prg_ram_shift", static_cast<std::uint64_t>(header.prg_ram_shift));
    json.set("prg_nvram_shift", static_cast<std::uint64_t>(header.prg_nvram_shift));
    json.set("chr_ram_shift", static_cast<std::uint64_t>(header.chr_ram_shift));
    json.set("chr_nvram_shift", static_cast<std::uint64_t>(header.chr_nvram_shift));
    json.set("misc_rom_count", static_cast<std::uint64_t>(header.misc_rom_count));
    json.set("misc_size", static_cast<std::uint64_t>(misc_size));
    json.set("default_expansion_device",
             static_cast<std::uint64_t>(header.default_expansion_device));
    json.set("header_hex", image.hex(0, 16));
    write_text_file(output_dir / "header.json", json.dump(2) + "\n");
    if (progress) progress->advance();

    std::size_t offset = 16;
    if (trainer_size != 0) {
        image.slice(offset, trainer_size).write_file(output_dir / "trainer.bin");
        offset += trainer_size;
    }
    image.slice(offset, header.prg_size).write_file(output_dir / "prg.bin");
    if (progress) progress->advance();
    offset += header.prg_size;
    image.slice(offset, header.chr_size).write_file(output_dir / "chr.bin");
    if (progress) progress->advance();
    offset += header.chr_size;
    if (misc_size != 0) {
        image.slice(offset, misc_size).write_file(output_dir / "misc.bin");
    }
    if (progress) progress->advance();
    if (progress) progress->finish();
}

void pack_nes(const fs::path& directory, const fs::path& output, Progress* progress) {
    if (!fs::exists(directory / "header.json")) {
        throw Error("NES pack input is missing header.json");
    }
    if (!fs::exists(directory / "prg.bin") || !fs::exists(directory / "chr.bin")) {
        throw Error("NES pack input is missing prg.bin or chr.bin");
    }
    const Json metadata = Json::parse(read_text_file(directory / "header.json"));
    if (metadata.contains("format") && metadata.get_string("format") != "nes") {
        throw Error("header.json does not describe a NES ROM");
    }

    std::array<std::uint8_t, 16> header{};
    if (metadata.contains("header_hex")) {
        const ByteBuffer raw = ByteBuffer::from_hex(metadata.get_string("header_hex"));
        if (raw.size() != header.size()) throw Error("NES header_hex must be 16 bytes");
        for (std::size_t i = 0; i < header.size(); ++i) header[i] = raw.at(i);
    } else {
        header = {0x4E, 0x45, 0x53, 0x1A};
    }
    const ByteBuffer base_buffer(ByteBuffer::Storage(header.begin(), header.end()));
    const NesHeader base = parse_nes_header(base_buffer);

    const ByteBuffer prg = ByteBuffer::read_file(directory / "prg.bin");
    const ByteBuffer chr = ByteBuffer::read_file(directory / "chr.bin");
    const bool trainer_present = fs::exists(directory / "trainer.bin");
    const ByteBuffer trainer = trainer_present ? ByteBuffer::read_file(directory / "trainer.bin")
                                               : ByteBuffer::zeros(0);
    if (trainer_present && trainer.size() != kTrainerSize) {
        throw Error("trainer.bin must be exactly 512 bytes");
    }
    if (!trainer_present && bool_field(metadata, "trainer", base.trainer)) {
        throw Error("header.json marks a trainer but trainer.bin is missing");
    }
    const ByteBuffer misc = fs::exists(directory / "misc.bin")
                                ? ByteBuffer::read_file(directory / "misc.bin")
                                : ByteBuffer::zeros(0);

    const bool nes2 = metadata.contains("ines_version")
                          ? metadata.get_int("ines_version", base.nes2 ? 2 : 1) == 2
                          : base.nes2;
    const std::uint32_t mapper = uint_field(metadata, "mapper", base.mapper);
    const std::uint32_t submapper = uint_field(metadata, "submapper", base.submapper);
    if (mapper > 0xFFF) throw Error("NES mapper number is out of range");
    if (submapper > 0x0F) throw Error("NES submapper number is out of range");

    bool mirroring_vertical = base.mirroring_vertical;
    bool four_screen = bool_field(metadata, "four_screen", base.four_screen);
    if (metadata.contains("mirroring")) {
        const std::string mirroring = lowercase(metadata.get_string("mirroring"));
        if (mirroring == "vertical") {
            mirroring_vertical = true;
            four_screen = false;
        } else if (mirroring == "horizontal") {
            mirroring_vertical = false;
            four_screen = false;
        } else if (mirroring == "four-screen" || mirroring == "four_screen") {
            mirroring_vertical = false;
            four_screen = true;
        } else {
            throw Error("Unknown NES mirroring: " + metadata.get_string("mirroring"));
        }
    }
    const bool battery = bool_field(metadata, "battery", base.battery);
    if (four_screen) mirroring_vertical = false;
    const std::uint8_t console_type =
        static_cast<std::uint8_t>(uint_field(metadata, "console_type", base.console_type) & 0x03);
    const std::string tv_system = string_field(metadata, "tv_system", base.tv_system);

    const EncodedSize prg_size =
        encode_size(static_cast<std::uint32_t>(prg.size()), kPrgUnit, nes2,
                    nes2 ? 0xEFFU : 0xFFU);
    const EncodedSize chr_size =
        encode_size(static_cast<std::uint32_t>(chr.size()), kChrUnit, nes2,
                    nes2 ? 0xEFFU : 0xFFU);

    header[0] = 0x4E;
    header[1] = 0x45;
    header[2] = 0x53;
    header[3] = 0x1A;
    header[4] = prg_size.lsb;
    header[5] = chr_size.lsb;
    header[6] = static_cast<std::uint8_t>(((mapper & 0x0F) << 4) |
                                          (mirroring_vertical ? 0x01 : 0) |
                                          (battery ? 0x02 : 0) |
                                          (trainer_present ? 0x04 : 0) |
                                          (four_screen ? 0x08 : 0));
    header[7] = static_cast<std::uint8_t>((((mapper >> 4) & 0x0F) << 4) | console_type);
    if (nes2) header[7] |= 0x08;
    if (nes2) {
        header[8] = static_cast<std::uint8_t>(((submapper & 0x0F) << 4) |
                                              ((mapper >> 8) & 0x0F));
        header[9] = static_cast<std::uint8_t>((chr_size.msb_nibble << 4) | prg_size.msb_nibble);
        const std::uint8_t prg_ram_shift =
            metadata.contains("prg_ram_shift")
                ? static_cast<std::uint8_t>(metadata.get_uint("prg_ram_shift", base.prg_ram_shift) & 0x0F)
                : (metadata.contains("prg_ram_size")
                       ? shift_for_size(uint_field(metadata, "prg_ram_size", 0), "PRG RAM")
                       : base.prg_ram_shift);
        const std::uint8_t prg_nvram_shift =
            metadata.contains("prg_nvram_shift")
                ? static_cast<std::uint8_t>(metadata.get_uint("prg_nvram_shift", base.prg_nvram_shift) & 0x0F)
                : (metadata.contains("prg_nvram_size")
                       ? shift_for_size(uint_field(metadata, "prg_nvram_size", 0), "PRG NVRAM")
                       : base.prg_nvram_shift);
        const std::uint8_t chr_ram_shift =
            metadata.contains("chr_ram_shift")
                ? static_cast<std::uint8_t>(metadata.get_uint("chr_ram_shift", base.chr_ram_shift) & 0x0F)
                : (metadata.contains("chr_ram_size")
                       ? shift_for_size(uint_field(metadata, "chr_ram_size", 0), "CHR RAM")
                       : base.chr_ram_shift);
        const std::uint8_t chr_nvram_shift =
            metadata.contains("chr_nvram_shift")
                ? static_cast<std::uint8_t>(metadata.get_uint("chr_nvram_shift", base.chr_nvram_shift) & 0x0F)
                : (metadata.contains("chr_nvram_size")
                       ? shift_for_size(uint_field(metadata, "chr_nvram_size", 0), "CHR NVRAM")
                       : base.chr_nvram_shift);
        header[10] = static_cast<std::uint8_t>((prg_nvram_shift << 4) | prg_ram_shift);
        header[11] = static_cast<std::uint8_t>((chr_nvram_shift << 4) | chr_ram_shift);
        header[12] = static_cast<std::uint8_t>((base.raw[12] & 0xFC) | tv_code(tv_system));
        std::uint8_t misc_count =
            static_cast<std::uint8_t>(uint_field(metadata, "misc_rom_count", base.misc_rom_count) & 0x03);
        if (!misc.empty() && misc_count == 0) misc_count = 1;
        if (misc.empty()) misc_count = 0;
        header[14] = static_cast<std::uint8_t>((base.raw[14] & 0xFC) | misc_count);
        header[15] = static_cast<std::uint8_t>(
            uint_field(metadata, "default_expansion_device", base.default_expansion_device));
    } else {
        if (metadata.contains("prg_ram_size")) {
            const std::uint32_t size = uint_field(metadata, "prg_ram_size", base.prg_ram_size);
            if (size % 8192 != 0 || size / 8192 > 255) {
                throw Error("iNES PRG RAM size must be a multiple of 8 KiB up to 2040 KiB");
            }
            header[8] = static_cast<std::uint8_t>(size / 8192);
        } else {
            header[8] = base.raw[8];
        }
        header[9] = static_cast<std::uint8_t>(lowercase(tv_system) == "pal" ? 1 : 0);
        header[15] = static_cast<std::uint8_t>(
            uint_field(metadata, "default_expansion_device", base.default_expansion_device));
    }

    ByteBuffer result;
    result.append(header.data(), header.size());
    if (trainer_present) result.append(trainer);
    result.append(prg);
    result.append(chr);
    result.append(misc);
    if (output.has_parent_path()) ensure_directory(output.parent_path());
    result.write_file(output);
    if (progress) {
        progress->set_total(1);
        progress->advance();
        progress->finish();
    }
}

} // namespace repacker
