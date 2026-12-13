#include <catch2/catch_test_macros.hpp>

#include "repacker/disc/gamecube.h"
#include "repacker/fingerprint.h"
#include "repacker/repacker.h"
#include "test_helpers.h"

#include <cstdint>
#include <string>
#include <vector>

using testutil::TempDir;
using testutil::read_bytes;
using testutil::write_bytes;

namespace fs = std::filesystem;

namespace {

constexpr std::uint32_t kApploaderOffset = 0x2440;
constexpr std::uint32_t kDolOffset = 0x2560;
constexpr std::uint32_t kFstOffset = 0x2680;
constexpr std::uint32_t kFstSize = 0x40;
constexpr std::uint32_t kDataStart = 0x26C0;

void put32(std::vector<std::uint8_t>& image, std::size_t offset, std::uint32_t value) {
    image[offset] = static_cast<std::uint8_t>(value >> 24);
    image[offset + 1] = static_cast<std::uint8_t>(value >> 16);
    image[offset + 2] = static_cast<std::uint8_t>(value >> 8);
    image[offset + 3] = static_cast<std::uint8_t>(value);
}

void put_text(std::vector<std::uint8_t>& image, std::size_t offset, const std::string& text) {
    for (std::size_t i = 0; i < text.size(); ++i) {
        image[offset + i] = static_cast<std::uint8_t>(text[i]);
    }
}

std::vector<std::uint8_t> build_gamecube() {
    std::vector<std::uint8_t> image(kDataStart + 0x30, 0);
    put32(image, 0x1C, 0xC2339F3DU);
    put_text(image, 0x20, "TEST GAME");
    put32(image, 0x420, kDolOffset);
    put32(image, 0x424, kFstOffset);
    put32(image, 0x428, kFstSize);
    put32(image, 0x42C, kFstSize);
    put32(image, 0x430, kDataStart);
    put32(image, 0x434, 0x30);
    put32(image, 0x440 + 0x18, 1);

    put_text(image, kApploaderOffset, "2026/01/01");
    put32(image, kApploaderOffset + 0x10, 0x81200000U);
    put32(image, kApploaderOffset + 0x14, 0x100);
    put32(image, kApploaderOffset + 0x18, 0);
    for (std::size_t i = 0; i < 0x100; ++i) {
        image[kApploaderOffset + 0x20 + i] = static_cast<std::uint8_t>(i * 7);
    }

    put32(image, kDolOffset + 0x00, 0x100);
    put32(image, kDolOffset + 0x1C, 0x80003100U);
    put32(image, kDolOffset + 0x38, 0x20);
    for (std::size_t i = 0; i < 0x20; ++i) {
        image[kDolOffset + 0x100 + i] = static_cast<std::uint8_t>(0xA0 + i);
    }

    const std::string names("data\0hello.bin\0", 15);
    put32(image, kFstOffset + 0, 0x01000000U);
    put32(image, kFstOffset + 4, 0);
    put32(image, kFstOffset + 8, 3);
    put32(image, kFstOffset + 12, 0x01000000U | 36U);
    put32(image, kFstOffset + 16, 0);
    put32(image, kFstOffset + 20, 3);
    put32(image, kFstOffset + 24, 0x02000000U | 41U);
    put32(image, kFstOffset + 28, kDataStart);
    put32(image, kFstOffset + 32, 0x30);
    for (std::size_t i = 0; i < names.size(); ++i) {
        image[kFstOffset + 36 + i] = static_cast<std::uint8_t>(names[i]);
    }
    for (std::size_t i = 0; i < 0x30; ++i) {
        image[kDataStart + i] = static_cast<std::uint8_t>(0x40 + i);
    }
    return image;
}

} // namespace

TEST_CASE("GameCube ISO detection and unpack") {
    TempDir temp("gamecube");
    write_bytes(temp / "game.iso", build_gamecube());
    CHECK(repacker::is_gamecube_image(repacker::ByteBuffer(build_gamecube())));
    const auto detected = repacker::detect_path(temp / "game.iso");
    CHECK(detected.console == repacker::Console::GameCube);
    CHECK(detected.kind == repacker::ContainerKind::DiscImage);
    CHECK(detected.format == "gamecube");

    const fs::path out = temp / "out";
    repacker::unpack_gamecube(temp / "game.iso", out);
    CHECK(read_bytes(out / "sys" / "boot.bin").size() == 0x440);
    CHECK(read_bytes(out / "sys" / "bi2.bin").size() == 0x2000);
    CHECK(read_bytes(out / "sys" / "apploader.img").size() == 0x120);
    CHECK(read_bytes(out / "sys" / "main.dol").size() == 0x120);
    CHECK(read_bytes(out / "sys" / "fst.bin").size() == kFstSize);
    const std::vector<std::uint8_t> hello = read_bytes(out / "files" / "data" / "hello.bin");
    CHECK(hello.size() == 0x30);
    CHECK(hello[0] == 0x40);
}

TEST_CASE("GameCube pack rebuilds FST offsets and file data") {
    TempDir temp("gamecube-pack");
    write_bytes(temp / "game.iso", build_gamecube());
    const fs::path out = temp / "out";
    repacker::unpack_path(temp / "game.iso", out);

    std::vector<std::uint8_t> hello = read_bytes(out / "files" / "data" / "hello.bin");
    hello[0] = 0xFE;
    hello.push_back(0xAA);
    hello.push_back(0xBB);
    write_bytes(out / "files" / "data" / "hello.bin", hello);

    const fs::path rebuilt = temp / "rebuilt.iso";
    const auto packed = repacker::pack_path(out, rebuilt);
    CHECK(packed.detection.console == repacker::Console::GameCube);
    CHECK(repacker::is_gamecube_image(repacker::ByteBuffer(read_bytes(rebuilt))));

    const std::vector<std::uint8_t> image = read_bytes(rebuilt);
    CHECK(image.size() > 0x26C0);
    const fs::path second = temp / "second";
    repacker::unpack_gamecube(rebuilt, second);
    const std::vector<std::uint8_t> rebuilt_hello =
        read_bytes(second / "files" / "data" / "hello.bin");
    CHECK(rebuilt_hello == hello);
    CHECK(read_bytes(second / "sys" / "main.dol") == read_bytes(out / "sys" / "main.dol"));
}

TEST_CASE("GameCube folder detection and dispatch") {
    TempDir temp("gamecube-detect");
    write_bytes(temp / "game.iso", build_gamecube());
    const fs::path out = temp / "out";
    const auto unpacked = repacker::unpack_path(temp / "game.iso", out);
    CHECK(unpacked.detection.console == repacker::Console::GameCube);
    const auto folder = repacker::detect_path(out);
    CHECK(folder.console == repacker::Console::GameCube);
    CHECK(folder.kind == repacker::ContainerKind::DiscFolder);
    const fs::path rebuilt = temp / "rebuilt.iso";
    repacker::pack_path(out, rebuilt);
    CHECK(repacker::is_gamecube_image(repacker::ByteBuffer(read_bytes(rebuilt))));
}
