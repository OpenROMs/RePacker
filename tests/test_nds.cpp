#include <catch2/catch_test_macros.hpp>

#include "repacker/cartridge/nds.h"
#include "repacker/checksum.h"
#include "repacker/fingerprint.h"
#include "repacker/repacker.h"
#include "test_helpers.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

using testutil::TempDir;
using testutil::read_bytes;
using testutil::read_text;
using testutil::write_bytes;

namespace fs = std::filesystem;

namespace {

const std::array<std::uint8_t, 156> kNintendoLogo = {
    0x24, 0xFF, 0xAE, 0x51, 0x69, 0x9A, 0xA2, 0x21, 0x3D, 0x84, 0x82, 0x0A, 0x84, 0xE4,
    0x09, 0xAD, 0x11, 0x24, 0x8B, 0x98, 0xC0, 0x81, 0x7F, 0x21, 0xA3, 0x52, 0xBE, 0x19,
    0x93, 0x09, 0xCE, 0x20, 0x10, 0x46, 0x4A, 0x4A, 0xF8, 0x27, 0x31, 0xEC, 0x58, 0xC7,
    0xE8, 0x33, 0x82, 0xE3, 0xCE, 0xBF, 0x85, 0xF4, 0xDF, 0x94, 0xCE, 0x4B, 0x09, 0xC1,
    0x94, 0x56, 0x8A, 0xC0, 0x13, 0x72, 0xA7, 0xFC, 0x9F, 0x84, 0x4D, 0x73, 0xA3, 0xCA,
    0x9A, 0x61, 0x58, 0x97, 0xA3, 0x27, 0xFC, 0x03, 0x98, 0x76, 0x23, 0x1D, 0xC7, 0x61,
    0x03, 0x04, 0xAE, 0x56, 0xBF, 0x38, 0x84, 0x00, 0x40, 0xA7, 0x0E, 0xFD, 0xFF, 0x52,
    0xFE, 0x03, 0x6F, 0x95, 0x30, 0xF1, 0x97, 0xFB, 0xC0, 0x85, 0x60, 0xD6, 0x80, 0x25,
    0xA9, 0x63, 0xBE, 0x03, 0x01, 0x4E, 0x38, 0xE2, 0xF9, 0xA2, 0x34, 0xFF, 0xBB, 0x3E,
    0x03, 0x44, 0x78, 0x00, 0x90, 0xCB, 0x88, 0x11, 0x3A, 0x94, 0x65, 0xC0, 0x7C, 0x63,
    0x87, 0xF0, 0x3C, 0xAF, 0xD6, 0x25, 0xE4, 0x8B, 0x38, 0x0A, 0xAC, 0x72, 0x21, 0xD4,
    0xF8, 0x07};

void put_u16le(std::vector<std::uint8_t>& data, std::size_t offset, std::uint16_t value) {
    data[offset] = static_cast<std::uint8_t>(value);
    data[offset + 1] = static_cast<std::uint8_t>(value >> 8);
}

void put_u32le(std::vector<std::uint8_t>& data, std::size_t offset, std::uint32_t value) {
    data[offset] = static_cast<std::uint8_t>(value);
    data[offset + 1] = static_cast<std::uint8_t>(value >> 8);
    data[offset + 2] = static_cast<std::uint8_t>(value >> 16);
    data[offset + 3] = static_cast<std::uint8_t>(value >> 24);
}

std::uint32_t get_u32le(const std::vector<std::uint8_t>& data, std::size_t offset) {
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24);
}

void write_at(std::vector<std::uint8_t>& image, std::size_t offset,
              const std::vector<std::uint8_t>& bytes) {
    for (std::size_t i = 0; i < bytes.size(); ++i) image[offset + i] = bytes[i];
}

std::vector<std::uint8_t> make_nds_fixture() {
    constexpr std::uint32_t header_region = 0x4000;
    constexpr std::uint32_t arm9_offset = 0x4000;
    constexpr std::uint32_t arm9_size = 0x4000;
    constexpr std::uint32_t arm7_offset = 0x8000;
    constexpr std::uint32_t arm7_size = 0x1000;
    constexpr std::uint32_t overlay_table_offset = 0x9000;
    constexpr std::uint32_t overlay_data_offset = 0x9020;
    constexpr std::uint32_t overlay_size = 0x100;
    constexpr std::uint32_t fnt_offset = 0xA000;
    constexpr std::uint32_t fat_offset = 0xB000;
    constexpr std::uint32_t banner_offset = 0xB100;
    constexpr std::uint32_t banner_size = 0x840;
    constexpr std::uint32_t hello_offset = 0xC000;
    constexpr std::uint32_t hello_size = 0x100;
    constexpr std::uint32_t inner_offset = 0xC100;
    constexpr std::uint32_t inner_size = 0x80;
    constexpr std::uint32_t orphan_offset = 0xC180;
    constexpr std::uint32_t orphan_size = 0x40;
    constexpr std::uint32_t total_size = 0xC1C0;

    std::vector<std::uint8_t> image(total_size, 0);

    const std::vector<std::uint8_t> arm9 = testutil::pattern(arm9_size, 0xA1A1A1A1U);
    const std::vector<std::uint8_t> arm7 = testutil::pattern(arm7_size, 0xB2B2B2B2U);
    const std::vector<std::uint8_t> banner = testutil::pattern(banner_size, 0xC3C3C3C3U);
    const std::vector<std::uint8_t> overlay = testutil::pattern(overlay_size, 0xD4D4D4D4U);
    const std::vector<std::uint8_t> hello = testutil::pattern(hello_size, 0xE5E5E5E5U);
    const std::vector<std::uint8_t> inner = testutil::pattern(inner_size, 0xF6F6F6F6U);
    const std::vector<std::uint8_t> orphan = testutil::pattern(orphan_size, 0x0A0B0C0DU);

    write_at(image, arm9_offset, arm9);
    write_at(image, arm7_offset, arm7);
    write_at(image, overlay_data_offset, overlay);
    write_at(image, banner_offset, banner);
    write_at(image, hello_offset, hello);
    write_at(image, inner_offset, inner);
    write_at(image, orphan_offset, orphan);

    // FNT: root table + sub table, then names.
    const std::uint32_t root_entries = 16;
    const std::uint32_t sub_entries = 33;
    std::vector<std::uint8_t> fnt(44, 0);
    put_u32le(fnt, 0, root_entries);
    put_u16le(fnt, 4, 0);
    put_u16le(fnt, 6, 0xF000);
    put_u32le(fnt, 8, sub_entries);
    put_u16le(fnt, 12, 1);
    put_u16le(fnt, 14, 0xF000);
    fnt[16] = 0x09;
    for (std::size_t i = 0; i < 9; ++i) fnt[17 + i] = static_cast<std::uint8_t>("hello.bin"[i]);
    fnt[26] = 0x83;
    fnt[27] = 's';
    fnt[28] = 'u';
    fnt[29] = 'b';
    put_u16le(fnt, 30, 0xF001);
    fnt[32] = 0x00;
    fnt[33] = 0x09;
    for (std::size_t i = 0; i < 9; ++i) fnt[34 + i] = static_cast<std::uint8_t>("inner.bin"[i]);
    fnt[43] = 0x00;
    write_at(image, fnt_offset, fnt);

    // FAT: hello, inner, overlay, orphan.
    put_u32le(image, fat_offset + 0, hello_offset);
    put_u32le(image, fat_offset + 4, hello_offset + hello_size);
    put_u32le(image, fat_offset + 8, inner_offset);
    put_u32le(image, fat_offset + 12, inner_offset + inner_size);
    put_u32le(image, fat_offset + 16, overlay_data_offset);
    put_u32le(image, fat_offset + 20, overlay_data_offset + overlay_size);
    put_u32le(image, fat_offset + 24, orphan_offset);
    put_u32le(image, fat_offset + 28, orphan_offset + orphan_size);

    // ARM9 overlay table entry: file id 2.
    put_u32le(image, overlay_table_offset + 0, 0);
    put_u32le(image, overlay_table_offset + 4, 0x02100000);
    put_u32le(image, overlay_table_offset + 8, 0x100);
    put_u32le(image, overlay_table_offset + 12, 0);
    put_u32le(image, overlay_table_offset + 16, 0);
    put_u32le(image, overlay_table_offset + 20, 0);
    put_u32le(image, overlay_table_offset + 24, 2);
    put_u32le(image, overlay_table_offset + 28, 0);

    // Header.
    const std::string title = "TEST GAME";
    for (std::size_t i = 0; i < title.size(); ++i) image[i] = static_cast<std::uint8_t>(title[i]);
    for (std::size_t i = 0; i < 4; ++i) image[0x0C + i] = static_cast<std::uint8_t>("TEST"[i]);
    image[0x10] = '0';
    image[0x11] = '1';
    image[0x12] = 0;
    image[0x14] = 0;
    image[0x1E] = 0;
    image[0x1F] = 0;
    put_u32le(image, 0x20, arm9_offset);
    put_u32le(image, 0x24, 0x02000000);
    put_u32le(image, 0x28, 0x02000000);
    put_u32le(image, 0x2C, arm9_size);
    put_u32le(image, 0x30, arm7_offset);
    put_u32le(image, 0x34, 0x02380000);
    put_u32le(image, 0x38, 0x02380000);
    put_u32le(image, 0x3C, arm7_size);
    put_u32le(image, 0x40, fnt_offset);
    put_u32le(image, 0x44, static_cast<std::uint32_t>(fnt.size()));
    put_u32le(image, 0x48, fat_offset);
    put_u32le(image, 0x4C, 32);
    put_u32le(image, 0x50, overlay_table_offset);
    put_u32le(image, 0x54, 32);
    put_u32le(image, 0x58, 0);
    put_u32le(image, 0x5C, 0);
    put_u32le(image, 0x68, banner_offset);
    put_u16le(image, 0x6C,
              repacker::crc16_nds(arm9.data(), arm9.size()));
    put_u32le(image, 0x80, total_size);
    put_u32le(image, 0x84, header_region);
    for (std::size_t i = 0; i < kNintendoLogo.size(); ++i) {
        image[0xC0 + i] = kNintendoLogo[i];
    }
    put_u16le(image, 0x15C, repacker::crc16_nds(kNintendoLogo.data(), kNintendoLogo.size()));
    put_u16le(image, 0x15E, repacker::crc16_nds(image.data(), 0x15E));
    return image;
}

} // namespace

TEST_CASE("NDS fixture parses with consistent offsets and checksums") {
    const std::vector<std::uint8_t> image = make_nds_fixture();
    const repacker::ByteBuffer buffer(image);
    REQUIRE(repacker::is_nds_image(buffer));
    const repacker::NdsHeader header = repacker::parse_nds_header(buffer);
    CHECK(header.title == "TEST GAME");
    CHECK(header.arm9_offset == 0x4000);
    CHECK(header.arm9_size == 0x4000);
    CHECK(header.fnt_size == 44);
    CHECK(header.fat_size == 32);
    CHECK(header.logo_crc == 0xCF56);
    CHECK(header.header_crc == repacker::crc16_nds(buffer.data(), 0x15E));
    CHECK(header.secure_area_crc ==
          repacker::crc16_nds(buffer.data() + header.arm9_offset, 0x4000));
}

TEST_CASE("NDS unpack exposes NitroFS, overlays, banner and header") {
    TempDir temp("nds-unpack");
    const std::vector<std::uint8_t> image = make_nds_fixture();
    write_bytes(temp / "game.nds", image);

    const fs::path out = temp / "out";
    repacker::unpack_nds(temp / "game.nds", out);

    CHECK(read_bytes(out / "header.bin").size() == 0x4000);
    CHECK(read_bytes(out / "arm9.bin") == testutil::pattern(0x4000, 0xA1A1A1A1U));
    CHECK(read_bytes(out / "arm7.bin") == testutil::pattern(0x1000, 0xB2B2B2B2U));
    CHECK(read_bytes(out / "banner.bin") == testutil::pattern(0x840, 0xC3C3C3C3U));
    CHECK(read_bytes(out / "arm9_overlay_table.bin").size() == 32);
    CHECK(read_bytes(out / "arm9_overlays/overlay_0.bin") ==
          testutil::pattern(0x100, 0xD4D4D4D4U));
    CHECK(read_bytes(out / "data/hello.bin") == testutil::pattern(0x100, 0xE5E5E5E5U));
    CHECK(read_bytes(out / "data/sub/inner.bin") == testutil::pattern(0x80, 0xF6F6F6F6U));
    CHECK(read_bytes(out / "fat/file_3.bin") == testutil::pattern(0x40, 0x0A0B0C0DU));

    const repacker::Json header = repacker::Json::parse(read_text(out / "header.json"));
    CHECK(header.get_string("format") == "nds");
    CHECK(header.get_string("console") == "nds");
    CHECK(header.get_int("fat_entries") == 4);
    CHECK(header.get_int("nitrofs_files") == 2);
    CHECK(header.get_int("orphan_files") == 1);
    CHECK(header.get_int("arm9_overlay_count") == 1);
}

TEST_CASE("NDS repack recalculates FNT/FAT offsets and header CRCs") {
    TempDir temp("nds-repack");
    const std::vector<std::uint8_t> image = make_nds_fixture();
    write_bytes(temp / "game.nds", image);

    const fs::path unpacked = temp / "unpacked";
    repacker::unpack_nds(temp / "game.nds", unpacked);

    std::vector<std::uint8_t> modified = testutil::pattern(0x100, 0x99999999U);
    write_bytes(unpacked / "data/hello.bin", modified);

    const fs::path rebuilt = temp / "rebuilt.nds";
    repacker::pack_nds(unpacked, rebuilt);

    const std::vector<std::uint8_t> bytes = read_bytes(rebuilt);
    REQUIRE(repacker::is_nds_image(repacker::ByteBuffer(bytes)));

    const repacker::ByteBuffer buffer(bytes);
    const repacker::NdsHeader header = repacker::parse_nds_header(buffer);
    CHECK(header.total_used_rom_size == bytes.size());
    CHECK(header.logo_crc == 0xCF56);
    CHECK(header.header_crc == repacker::crc16_nds(buffer.data(), 0x15E));
    CHECK(header.secure_area_crc ==
          repacker::crc16_nds(buffer.data() + header.arm9_offset, 0x4000));
    CHECK(header.fnt_offset + header.fnt_size <= bytes.size());
    CHECK(header.fat_offset + header.fat_size <= bytes.size());
    CHECK(header.banner_offset + 0x840 <= bytes.size());

    // The FNT root table must still describe the root and its first file id.
    const std::uint32_t root_entry_start = get_u32le(bytes, header.fnt_offset);
    CHECK(root_entry_start >= 8);
    CHECK(root_entry_start < header.fnt_size);
    CHECK((bytes[header.fnt_offset + root_entry_start] & 0x7F) == 9);

    const fs::path unpacked_again = temp / "unpacked-again";
    repacker::unpack_nds(rebuilt, unpacked_again);
    CHECK(read_bytes(unpacked_again / "data/hello.bin") == modified);
    CHECK(read_bytes(unpacked_again / "data/sub/inner.bin") ==
          testutil::pattern(0x80, 0xF6F6F6F6U));
    CHECK(read_bytes(unpacked_again / "arm9_overlays/overlay_0.bin") ==
          testutil::pattern(0x100, 0xD4D4D4D4U));
    CHECK(read_bytes(unpacked_again / "fat/file_3.bin") ==
          testutil::pattern(0x40, 0x0A0B0C0DU));
    CHECK(read_bytes(unpacked_again / "banner.bin") ==
          testutil::pattern(0x840, 0xC3C3C3C3U));

    const fs::path rebuilt_again = temp / "rebuilt-again.nds";
    repacker::pack_nds(unpacked_again, rebuilt_again);
    CHECK(read_bytes(rebuilt_again) == bytes);
}

TEST_CASE("NDS dispatch unpack and pack round-trip") {
    TempDir temp("nds-dispatch");
    write_bytes(temp / "game.nds", make_nds_fixture());

    const fs::path unpacked = temp / "folder";
    const repacker::OperationResult unpacked_result =
        repacker::unpack_path(temp / "game.nds", unpacked);
    CHECK(unpacked_result.detection.console == repacker::Console::NDS);
    CHECK(unpacked_result.files.size() > 5);
    CHECK(fs::exists(unpacked / "repacker.json"));

    const repacker::DetectionResult detected = repacker::detect_path(unpacked);
    CHECK(detected.console == repacker::Console::NDS);
    CHECK(detected.kind == repacker::ContainerKind::CartridgeFolder);

    const fs::path rebuilt = temp / "rebuilt.nds";
    const repacker::OperationResult packed_result = repacker::pack_path(unpacked, rebuilt);
    CHECK(packed_result.detection.console == repacker::Console::NDS);
    CHECK(packed_result.bytes == read_bytes(rebuilt).size());
    CHECK(repacker::is_nds_image(repacker::ByteBuffer(read_bytes(rebuilt))));
}
