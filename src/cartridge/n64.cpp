#include "repacker/cartridge/n64.h"

#include "repacker/checksum.h"
#include "repacker/error.h"
#include "repacker/json.h"
#include "repacker/path_utils.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <utility>

namespace repacker {
namespace {

constexpr std::size_t kHeaderSize = 0x40;
constexpr std::size_t kIpl3Offset = 0x40;
constexpr std::size_t kIpl3Size = 0x1000 - 0x40;
constexpr std::size_t kChecksumStart = 0x1000;
constexpr std::size_t kChecksumLength = 0x100000;
constexpr std::size_t kMinimumCrcSize = kChecksumStart + kChecksumLength;
constexpr std::uint32_t kZ64Magic = 0x80371240U;

std::uint32_t rotate_left(std::uint32_t value, unsigned shift) {
    shift &= 31U;
    return shift == 0 ? value : ((value << shift) | (value >> (32 - shift)));
}

std::uint32_t cic_seed(N64Cic cic) {
    switch (cic) {
    case N64Cic::Cic6101:
    case N64Cic::Cic6102: return 0xF8CA4DDCU;
    case N64Cic::Cic6103: return 0xA3886759U;
    case N64Cic::Cic6105: return 0xDF26F436U;
    case N64Cic::Cic6106: return 0x1FEA617AU;
    }
    return 0xF8CA4DDCU;
}

std::string trim_field(const ByteBuffer& data, std::size_t offset, std::size_t length) {
    std::string value;
    value.reserve(length);
    for (std::size_t i = 0; i < length; ++i) {
        const char c = static_cast<char>(data.at(offset + i));
        if (c == '\0') break;
        value.push_back(c);
    }
    while (!value.empty() && (value.back() == ' ' || value.back() == '\0')) value.pop_back();
    return value;
}

void write_fixed(std::array<std::uint8_t, kHeaderSize>& data, std::size_t offset,
                 std::size_t length, const std::string& value) {
    for (std::size_t i = 0; i < length; ++i) {
        data[offset + i] = i < value.size() ? static_cast<std::uint8_t>(value[i]) : 0;
    }
}

std::uint32_t uint_field(const Json& json, const std::string& key, std::uint32_t fallback) {
    return json.contains(key) ? static_cast<std::uint32_t>(json.get_uint(key, fallback))
                              : fallback;
}

std::string string_field(const Json& json, const std::string& key, const std::string& fallback) {
    return json.contains(key) ? json.get_string(key, fallback) : fallback;
}

std::string normalize_order(const std::string& value) {
    const std::string order = lowercase(value);
    if (order == "z64" || order == "big" || order == "big-endian" || order == "be") return "z64";
    if (order == "v64" || order == "byteswapped" || order == "byte-swapped" || order == "swap")
        return "v64";
    if (order == "n64" || order == "little" || order == "little-endian" || order == "le")
        return "n64";
    throw Error("Unknown N64 byte order: " + value + " (expected z64, v64 or n64)");
}

ByteBuffer swap_pairs(const ByteBuffer& image) {
    ByteBuffer result = image;
    if (result.size() % 2 != 0) result.append(static_cast<std::uint8_t>(0));
    for (std::size_t i = 0; i + 1 < result.size(); i += 2) {
        std::swap(result.data()[i], result.data()[i + 1]);
    }
    return result;
}

ByteBuffer swap_words(const ByteBuffer& image) {
    ByteBuffer result = image;
    if (result.size() % 4 != 0) result.resize((result.size() + 3) & ~std::size_t(3), 0);
    for (std::size_t i = 0; i + 3 < result.size(); i += 4) {
        std::swap(result.data()[i], result.data()[i + 3]);
        std::swap(result.data()[i + 1], result.data()[i + 2]);
    }
    return result;
}

} // namespace

bool is_n64_image(const ByteBuffer& image) {
    if (image.size() < 4) return false;
    return image.starts_with("\x80\x37\x12\x40") || image.starts_with("\x37\x80\x40\x12") ||
           image.starts_with("\x40\x12\x37\x80");
}

std::string detect_n64_byte_order(const ByteBuffer& image) {
    if (image.size() < 4) return "";
    if (image.starts_with("\x80\x37\x12\x40")) return "z64";
    if (image.starts_with("\x37\x80\x40\x12")) return "v64";
    if (image.starts_with("\x40\x12\x37\x80")) return "n64";
    return "";
}

ByteBuffer normalize_n64_to_z64(const ByteBuffer& image) {
    const std::string order = detect_n64_byte_order(image);
    if (order.empty()) throw Error("Not a Nintendo 64 ROM (unknown byte order)");
    if (order == "z64") return image;
    if (order == "v64") return swap_pairs(image);
    return swap_words(image);
}

ByteBuffer convert_n64_from_z64(const ByteBuffer& image, const std::string& byte_order) {
    const std::string order = normalize_order(byte_order);
    if (order == "z64") return image;
    if (order == "v64") return swap_pairs(image);
    return swap_words(image);
}

N64Header parse_n64_header(const ByteBuffer& canonical) {
    if (canonical.size() < kHeaderSize) throw Error("Nintendo 64 ROM header is truncated");
    if (canonical.read_u32be(0) != kZ64Magic) {
        throw Error("Nintendo 64 ROM is not in normalized big-endian form");
    }
    N64Header header;
    for (std::size_t i = 0; i < kHeaderSize; ++i) header.raw[i] = canonical.at(i);
    header.clock_rate = canonical.read_u32be(0x04);
    header.entry_point = canonical.read_u32be(0x08);
    header.release = canonical.read_u32be(0x0C);
    header.crc1 = canonical.read_u32be(0x10);
    header.crc2 = canonical.read_u32be(0x14);
    header.name = trim_field(canonical, 0x20, 20);
    header.manufacturer_id = trim_field(canonical, 0x38, 4);
    header.cartridge_id = trim_field(canonical, 0x3C, 2);
    header.country_code = canonical.at(0x3E);
    header.version = canonical.at(0x3F);
    return header;
}

N64Cic detect_n64_cic(const ByteBuffer& canonical) {
    if (canonical.size() < kIpl3Offset + kIpl3Size) {
        throw Error("Nintendo 64 ROM is missing the IPL3 boot code");
    }
    const std::uint32_t crc =
        crc32(canonical.data() + kIpl3Offset, kIpl3Size);
    switch (crc) {
    case 0x6170A4A1U: return N64Cic::Cic6101;
    case 0x90BB6CB5U: return N64Cic::Cic6102;
    case 0x0B050EE0U: return N64Cic::Cic6103;
    case 0x98BC2C86U: return N64Cic::Cic6105;
    case 0xACC8580AU: return N64Cic::Cic6106;
    default: return N64Cic::Cic6105;
    }
}

N64Checksum calculate_n64_crc(const ByteBuffer& canonical, N64Cic cic) {
    if (canonical.size() < kMinimumCrcSize) {
        throw Error("Nintendo 64 ROM must be at least 1 MiB + 4 KiB to calculate CRC1/CRC2");
    }
    std::uint32_t t1 = cic_seed(cic);
    std::uint32_t t2 = t1;
    std::uint32_t t3 = t1;
    std::uint32_t t4 = t1;
    std::uint32_t t5 = t1;
    std::uint32_t t6 = t1;

    for (std::size_t i = kChecksumStart; i < kMinimumCrcSize; i += 4) {
        const std::uint32_t d = canonical.read_u32be(i);
        if (t6 + d < t6) ++t4;
        t6 += d;
        t3 ^= d;
        const std::uint32_t r = rotate_left(d, d & 0x1F);
        t5 += r;
        if (t2 > d) {
            t2 ^= r;
        } else {
            t2 ^= t6 ^ d;
        }
        if (cic == N64Cic::Cic6105) {
            t1 += (canonical.read_u32be(kIpl3Offset + 0x0710 + (i & 0xFF)) ^ d);
        } else {
            t1 += t5 ^ d;
        }
    }

    N64Checksum result;
    switch (cic) {
    case N64Cic::Cic6103:
        result.crc1 = (t6 ^ t4) + t3;
        result.crc2 = (t5 ^ t2) + t1;
        break;
    case N64Cic::Cic6106:
        result.crc1 = (t6 * t4) + t3;
        result.crc2 = (t5 * t2) + t1;
        break;
    case N64Cic::Cic6101:
    case N64Cic::Cic6102:
    case N64Cic::Cic6105:
        result.crc1 = t6 ^ t4 ^ t3;
        result.crc2 = t5 ^ t2 ^ t1;
        break;
    }
    return result;
}

std::string n64_cic_name(N64Cic cic) {
    switch (cic) {
    case N64Cic::Cic6101: return "6101";
    case N64Cic::Cic6102: return "6102";
    case N64Cic::Cic6103: return "6103";
    case N64Cic::Cic6105: return "6105";
    case N64Cic::Cic6106: return "6106";
    }
    return "6105";
}

N64Cic n64_cic_from_string(const std::string& value) {
    std::string digits;
    for (char c : value) {
        if (c >= '0' && c <= '9') digits.push_back(c);
    }
    if (digits == "6101") return N64Cic::Cic6101;
    if (digits == "6102") return N64Cic::Cic6102;
    if (digits == "6103") return N64Cic::Cic6103;
    if (digits == "6105") return N64Cic::Cic6105;
    if (digits == "6106") return N64Cic::Cic6106;
    throw Error("Unknown Nintendo 64 CIC: " + value);
}

void unpack_n64(const fs::path& image_path, const fs::path& output_dir, Progress* progress) {
    const ByteBuffer source = ByteBuffer::read_file(image_path);
    const std::string byte_order = detect_n64_byte_order(source);
    if (byte_order.empty()) throw Error("Not a Nintendo 64 ROM (unknown byte order)");
    const ByteBuffer canonical = normalize_n64_to_z64(source);
    if (canonical.size() < 0x1000) throw Error("Nintendo 64 ROM is truncated");

    const N64Header header = parse_n64_header(canonical);
    const N64Cic cic = detect_n64_cic(canonical);

    ensure_directory(output_dir);
    if (progress) progress->set_total(4);

    Json json = Json::object();
    json.set("format", "n64");
    json.set("console", "n64");
    json.set("byte_order", byte_order);
    json.set("cic", n64_cic_name(cic));
    json.set("clock_rate", static_cast<std::uint64_t>(header.clock_rate));
    json.set("entry_point", static_cast<std::uint64_t>(header.entry_point));
    json.set("release", static_cast<std::uint64_t>(header.release));
    json.set("crc1", static_cast<std::uint64_t>(header.crc1));
    json.set("crc2", static_cast<std::uint64_t>(header.crc2));
    json.set("name", header.name);
    json.set("manufacturer_id", header.manufacturer_id);
    json.set("cartridge_id", header.cartridge_id);
    json.set("country_code", static_cast<std::uint64_t>(header.country_code));
    json.set("version", static_cast<std::uint64_t>(header.version));
    json.set("header_hex", canonical.hex(0, kHeaderSize));
    json.set("ipl3_size", static_cast<std::uint64_t>(kIpl3Size));
    json.set("rom_size", static_cast<std::uint64_t>(canonical.size() - 0x1000));
    json.set("source_size", static_cast<std::uint64_t>(source.size()));
    write_text_file(output_dir / "header.json", json.dump(2) + "\n");
    if (progress) progress->advance();

    canonical.slice(kIpl3Offset, kIpl3Size).write_file(output_dir / "ipl3.bin");
    if (progress) progress->advance();
    canonical.slice(0x1000, canonical.size() - 0x1000).write_file(output_dir / "rom.bin");
    if (progress) progress->advance();
    if (progress) progress->advance();
    if (progress) progress->finish();
}

void pack_n64(const fs::path& directory, const fs::path& output, const std::string& byte_order,
              Progress* progress) {
    if (!fs::exists(directory / "header.json")) {
        throw Error("N64 pack input is missing header.json");
    }
    if (!fs::exists(directory / "ipl3.bin") || !fs::exists(directory / "rom.bin")) {
        throw Error("N64 pack input is missing ipl3.bin or rom.bin");
    }
    const Json metadata = Json::parse(read_text_file(directory / "header.json"));
    if (metadata.contains("format") && metadata.get_string("format") != "n64") {
        throw Error("header.json does not describe a Nintendo 64 ROM");
    }

    std::array<std::uint8_t, kHeaderSize> header{};
    if (metadata.contains("header_hex")) {
        const ByteBuffer raw = ByteBuffer::from_hex(metadata.get_string("header_hex"));
        if (raw.size() != kHeaderSize) throw Error("N64 header_hex must be 0x40 bytes");
        for (std::size_t i = 0; i < kHeaderSize; ++i) header[i] = raw.at(i);
    }
    header[0] = 0x80;
    header[1] = 0x37;
    header[2] = 0x12;
    header[3] = 0x40;
    if (metadata.contains("clock_rate")) {
        const std::uint32_t value = uint_field(metadata, "clock_rate", 0);
        header[4] = static_cast<std::uint8_t>(value >> 24);
        header[5] = static_cast<std::uint8_t>(value >> 16);
        header[6] = static_cast<std::uint8_t>(value >> 8);
        header[7] = static_cast<std::uint8_t>(value);
    }
    if (metadata.contains("entry_point")) {
        const std::uint32_t value = uint_field(metadata, "entry_point", 0);
        header[8] = static_cast<std::uint8_t>(value >> 24);
        header[9] = static_cast<std::uint8_t>(value >> 16);
        header[10] = static_cast<std::uint8_t>(value >> 8);
        header[11] = static_cast<std::uint8_t>(value);
    }
    if (metadata.contains("release")) {
        const std::uint32_t value = uint_field(metadata, "release", 0);
        header[12] = static_cast<std::uint8_t>(value >> 24);
        header[13] = static_cast<std::uint8_t>(value >> 16);
        header[14] = static_cast<std::uint8_t>(value >> 8);
        header[15] = static_cast<std::uint8_t>(value);
    }
    header[16] = header[17] = header[18] = header[19] = 0;
    header[20] = header[21] = header[22] = header[23] = 0;
    if (metadata.contains("name")) write_fixed(header, 0x20, 20, metadata.get_string("name"));
    if (metadata.contains("manufacturer_id")) {
        write_fixed(header, 0x38, 4, metadata.get_string("manufacturer_id"));
    }
    if (metadata.contains("cartridge_id")) {
        write_fixed(header, 0x3C, 2, metadata.get_string("cartridge_id"));
    }
    header[0x3E] = static_cast<std::uint8_t>(uint_field(metadata, "country_code", header[0x3E]));
    header[0x3F] = static_cast<std::uint8_t>(uint_field(metadata, "version", header[0x3F]));

    const ByteBuffer ipl3 = ByteBuffer::read_file(directory / "ipl3.bin");
    if (ipl3.size() != kIpl3Size) throw Error("ipl3.bin must be exactly 0xFC0 bytes");
    const ByteBuffer rom = ByteBuffer::read_file(directory / "rom.bin");

    ByteBuffer canonical;
    canonical.append(header.data(), header.size());
    canonical.append(ipl3);
    canonical.append(rom);
    if (canonical.size() < kMinimumCrcSize) {
        throw Error("Nintendo 64 ROM must be at least 1 MiB + 4 KiB to calculate CRC1/CRC2");
    }

    N64Cic cic = detect_n64_cic(canonical);
    if (metadata.contains("cic")) {
        const std::string value = metadata.get_string("cic");
        if (!value.empty() && lowercase(value) != "auto") cic = n64_cic_from_string(value);
    }
    const N64Checksum checksum = calculate_n64_crc(canonical, cic);
    canonical.write_u32be(0x10, checksum.crc1);
    canonical.write_u32be(0x14, checksum.crc2);

    std::string order = byte_order;
    if (order.empty()) order = string_field(metadata, "byte_order", "z64");
    const ByteBuffer output_data = convert_n64_from_z64(canonical, order);
    if (output.has_parent_path()) ensure_directory(output.parent_path());
    output_data.write_file(output);
    if (progress) {
        progress->set_total(1);
        progress->advance();
        progress->finish();
    }
}

} // namespace repacker
