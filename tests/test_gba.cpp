#include <catch2/catch_test_macros.hpp>

#include "repacker/cartridge/gba.h"
#include "repacker/fingerprint.h"
#include "repacker/repacker.h"
#include "test_helpers.h"

#include <cstdint>
#include <string>
#include <vector>

using testutil::TempDir;
using testutil::read_bytes;
using testutil::read_text;
using testutil::write_bytes;

namespace fs = std::filesystem;

namespace {

std::uint8_t complement_sum(const std::vector<std::uint8_t>& rom) {
    std::uint8_t checksum = 0;
    for (std::size_t i = 0xA0; i <= 0xBC; ++i) checksum = static_cast<std::uint8_t>(checksum - rom[i]);
    return static_cast<std::uint8_t>(checksum - 0x19);
}

std::vector<std::uint8_t> build_gba() {
    std::vector<std::uint8_t> rom = testutil::pattern(0x10000, 0xABCDEF01U);
    const std::string title = "TEST GBA";
    for (std::size_t i = 0; i < title.size(); ++i) rom[0xA0 + i] = static_cast<std::uint8_t>(title[i]);
    rom[0xAC] = 'T';
    rom[0xAD] = 'E';
    rom[0xAE] = 'S';
    rom[0xAF] = 'T';
    rom[0xB0] = '0';
    rom[0xB1] = '1';
    rom[0xB2] = 0x96;
    rom[0xB3] = 0x00;
    rom[0xB4] = 0x00;
    rom[0xBC] = 0x01;
    rom[0xBD] = complement_sum(rom);
    return rom;
}

} // namespace

TEST_CASE("GBA unpack exposes header metadata") {
    TempDir temp("gba");
    write_bytes(temp / "game.gba", build_gba());
    const fs::path out = temp / "out";
    repacker::unpack_gba(temp / "game.gba", out);

    const repacker::Json json = repacker::Json::parse(read_text(out / "header.json"));
    CHECK(json.get_string("format") == "gba");
    CHECK(json.get_string("title") == "TEST GBA");
    CHECK(json.get_string("game_code") == "TEST");
    CHECK(json.get_string("maker_code") == "01");
    CHECK(json.get_int("software_version") == 1);
    CHECK(read_bytes(out / "rom.bin") == build_gba());
}

TEST_CASE("GBA repack recalculates the complement checksum") {
    TempDir temp("gba-pack");
    write_bytes(temp / "game.gba", build_gba());
    const fs::path out = temp / "out";
    repacker::unpack_gba(temp / "game.gba", out);

    std::vector<std::uint8_t> rom = read_bytes(out / "rom.bin");
    rom[0x400] ^= 0xFF;
    write_bytes(out / "rom.bin", rom);

    const fs::path rebuilt = temp / "rebuilt.gba";
    repacker::pack_gba(out, rebuilt);
    const std::vector<std::uint8_t> bytes = read_bytes(rebuilt);
    CHECK(bytes[0xBD] == complement_sum(bytes));
    CHECK(bytes[0x400] == rom[0x400]);
    CHECK(repacker::is_gba_image(repacker::ByteBuffer(bytes)));
}

TEST_CASE("GBA detection covers files, folders and dispatch") {
    TempDir temp("gba-detect");
    write_bytes(temp / "game.gba", build_gba());
    const auto file = repacker::detect_path(temp / "game.gba");
    CHECK(file.console == repacker::Console::GBA);
    CHECK(file.kind == repacker::ContainerKind::CartridgeImage);

    const fs::path folder = temp / "folder";
    const auto unpacked = repacker::unpack_path(temp / "game.gba", folder);
    CHECK(unpacked.detection.console == repacker::Console::GBA);
    const auto detected = repacker::detect_path(folder);
    CHECK(detected.console == repacker::Console::GBA);
    CHECK(detected.kind == repacker::ContainerKind::CartridgeFolder);

    const fs::path rebuilt = temp / "rebuilt.gba";
    const auto packed = repacker::pack_path(folder, rebuilt);
    CHECK(packed.detection.console == repacker::Console::GBA);
    CHECK(repacker::is_gba_image(repacker::ByteBuffer(read_bytes(rebuilt))));
}
