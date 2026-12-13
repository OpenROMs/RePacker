#include <catch2/catch_test_macros.hpp>

#include "repacker/disc/exefs.h"
#include "repacker/disc/romfs.h"
#include "repacker/fingerprint.h"
#include "repacker/repacker.h"
#include "repacker/sha256.h"
#include "test_helpers.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

using testutil::TempDir;
using testutil::read_bytes;
using testutil::read_text;
using testutil::write_bytes;
using testutil::write_text;

namespace fs = std::filesystem;

namespace {

std::string hex(const repacker::Sha256Digest& digest) {
    static const char* digits = "0123456789abcdef";
    std::string text;
    for (std::uint8_t byte : digest) {
        text.push_back(digits[byte >> 4]);
        text.push_back(digits[byte & 0x0F]);
    }
    return text;
}

std::vector<std::uint8_t> build_exefs() {
    std::vector<std::uint8_t> image(0x440, 0);
    const auto put32 = [&](std::size_t offset, std::uint32_t value) {
        image[offset] = static_cast<std::uint8_t>(value);
        image[offset + 1] = static_cast<std::uint8_t>(value >> 8);
        image[offset + 2] = static_cast<std::uint8_t>(value >> 16);
        image[offset + 3] = static_cast<std::uint8_t>(value >> 24);
    };
    std::memcpy(image.data(), ".code", 5);
    put32(8, 0x200);
    put32(12, 0x200);
    std::memcpy(image.data() + 16, "banner", 6);
    put32(24, 0x400);
    put32(28, 0x40);
    for (std::size_t i = 0; i < 0x200; ++i) image[0x200 + i] = static_cast<std::uint8_t>(i * 3);
    for (std::size_t i = 0; i < 0x40; ++i) image[0x400 + i] = static_cast<std::uint8_t>(0x80 + i);
    return image;
}

void verify_ivfc(const std::vector<std::uint8_t>& image) {
    REQUIRE(image.size() >= 0x1000);
    REQUIRE(std::memcmp(image.data(), "IVFC", 4) == 0);
    const auto u64 = [&](std::size_t offset) {
        std::uint64_t value = 0;
        for (int i = 7; i >= 0; --i) value = (value << 8) | image[offset + i];
        return value;
    };
    const std::uint64_t level1_size = u64(0x14);
    const std::uint64_t level2_size = u64(0x2C);
    const std::uint64_t level3_size = u64(0x44);
    const std::uint64_t level3_offset = 0x1000;
    const std::uint64_t level1_offset = level3_offset + ((level3_size + 0xFFF) & ~0xFFFULL);
    const std::uint64_t level2_offset = level1_offset + ((level1_size + 0xFFF) & ~0xFFFULL);
    REQUIRE(level2_offset + ((level2_size + 0xFFF) & ~0xFFFULL) <= image.size());

    const auto check_level = [&](std::uint64_t data_offset, std::uint64_t data_size,
                                 std::uint64_t hash_base) {
        const std::uint64_t blocks = (data_size + 0xFFF) / 0x1000;
        for (std::uint64_t i = 0; i < blocks; ++i) {
            const auto digest = repacker::sha256(image.data() + data_offset + i * 0x1000, 0x1000);
            REQUIRE(std::memcmp(image.data() + hash_base + i * 0x20, digest.data(), 32) == 0);
        }
    };
    check_level(level2_offset, level2_size, level1_offset);
    check_level(level1_offset, level1_size, 0x60);
    check_level(level3_offset, level3_size, level2_offset);
}

} // namespace

TEST_CASE("SHA-256 known vectors") {
    const auto empty = repacker::sha256("", 0);
    CHECK(hex(empty) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    const auto abc = repacker::sha256("abc", 3);
    CHECK(hex(abc) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

TEST_CASE("ExeFS unpack and repack round trip") {
    TempDir temp("exefs");
    const std::vector<std::uint8_t> source = build_exefs();
    write_bytes(temp / "game.exefs", source);
    const auto detected = repacker::detect_path(temp / "game.exefs");
    CHECK(detected.console == repacker::Console::Nintendo3DS);
    CHECK(detected.format == "exefs");

    const fs::path out = temp / "out";
    repacker::unpack_exefs(temp / "game.exefs", out);
    CHECK(read_bytes(out / "files" / "code.bin") ==
          std::vector<std::uint8_t>(source.begin() + 0x200, source.begin() + 0x400));
    CHECK(read_bytes(out / "files" / "banner.bin").size() == 0x40);
    CHECK(read_text(out / "header.json").find("\"format\": \"exefs\"") != std::string::npos);
    const auto folder = repacker::detect_path(out);
    CHECK(folder.console == repacker::Console::Nintendo3DS);
    CHECK(folder.format == "exefs");

    std::vector<std::uint8_t> code = read_bytes(out / "files" / "code.bin");
    code[0] = 0xEE;
    write_bytes(out / "files" / "code.bin", code);
    const fs::path rebuilt = temp / "rebuilt.exefs";
    repacker::pack_exefs(out, rebuilt);
    CHECK(repacker::is_exefs_image(repacker::ByteBuffer(read_bytes(rebuilt))));

    const fs::path second = temp / "second";
    repacker::unpack_exefs(rebuilt, second);
    CHECK(read_bytes(second / "files" / "code.bin") == code);
    CHECK(read_bytes(second / "files" / "banner.bin").size() == 0x40);
}

TEST_CASE("RomFS unpack and repack round trip with IVFC hashes") {
    TempDir temp("romfs");
    write_text(temp / "src/files/hello.txt", "hello romfs\n");
    write_bytes(temp / "src/files/data/nested.bin", testutil::pattern(300, 0x2468ACE0U));
    write_bytes(temp / "src/files/empty.bin", std::vector<std::uint8_t>{});
    fs::create_directories(temp / "src/files/emptydir");
    const fs::path unicode_name = fs::u8path("caf\u00e9.txt");
    write_text(temp / "src/files" / unicode_name, "unicode\n");

    const fs::path image = temp / "game.romfs";
    repacker::pack_romfs(temp / "src", image);
    const std::vector<std::uint8_t> packed = read_bytes(image);
    CHECK(repacker::is_romfs_image(repacker::ByteBuffer(packed)));
    verify_ivfc(packed);

    const auto detected = repacker::detect_path(image);
    CHECK(detected.console == repacker::Console::Nintendo3DS);
    CHECK(detected.format == "romfs");

    const fs::path out = temp / "out";
    repacker::unpack_romfs(image, out);
    CHECK(read_text(out / "files" / "hello.txt") == "hello romfs\n");
    CHECK(read_bytes(out / "files" / "data" / "nested.bin") ==
          testutil::pattern(300, 0x2468ACE0U));
    CHECK(read_bytes(out / "files" / "empty.bin").empty());
    CHECK(fs::is_directory(out / "files" / "emptydir"));
    CHECK(read_text(out / "files" / unicode_name) == "unicode\n");
    CHECK(read_text(out / "header.json").find("\"format\": \"romfs\"") != std::string::npos);

    const auto folder = repacker::detect_path(out);
    CHECK(folder.console == repacker::Console::Nintendo3DS);
    CHECK(folder.format == "romfs");

    std::vector<std::uint8_t> nested = read_bytes(out / "files" / "data" / "nested.bin");
    nested[0] ^= 0xFF;
    write_bytes(out / "files" / "data" / "nested.bin", nested);

    const fs::path rebuilt = temp / "rebuilt.romfs";
    repacker::pack_romfs(out, rebuilt);
    const std::vector<std::uint8_t> rebuilt_bytes = read_bytes(rebuilt);
    verify_ivfc(rebuilt_bytes);
    const fs::path second = temp / "second";
    repacker::unpack_romfs(rebuilt, second);
    CHECK(read_bytes(second / "files" / "data" / "nested.bin") == nested);
    CHECK(read_text(second / "files" / "hello.txt") == "hello romfs\n");
    CHECK(fs::is_directory(second / "files" / "emptydir"));
}

TEST_CASE("ExeFS and RomFS dispatch through the CLI API") {
    TempDir temp("3ds-dispatch");
    write_bytes(temp / "game.exefs", build_exefs());
    const fs::path exefs_out = temp / "exefs-out";
    const auto exefs_result = repacker::unpack_path(temp / "game.exefs", exefs_out);
    CHECK(exefs_result.detection.format == "exefs");
    CHECK(repacker::detect_path(exefs_out).kind == repacker::ContainerKind::CartridgeFolder);
    const fs::path exefs_rebuilt = temp / "rebuilt.exefs";
    repacker::pack_path(exefs_out, exefs_rebuilt);
    CHECK(repacker::is_exefs_image(repacker::ByteBuffer(read_bytes(exefs_rebuilt))));

    write_text(temp / "romfs-src/files/hello.txt", "dispatch\n");
    const fs::path romfs_image = temp / "game.romfs";
    repacker::pack_romfs(temp / "romfs-src", romfs_image);
    const fs::path romfs_out = temp / "romfs-out";
    const auto romfs_result = repacker::unpack_path(romfs_image, romfs_out);
    CHECK(romfs_result.detection.format == "romfs");
    CHECK(repacker::detect_path(romfs_out).kind == repacker::ContainerKind::CartridgeFolder);
    write_text(romfs_out / "files" / "hello.txt", "changed\n");
    const fs::path romfs_rebuilt = temp / "rebuilt.romfs";
    repacker::pack_path(romfs_out, romfs_rebuilt);
    verify_ivfc(read_bytes(romfs_rebuilt));
}
