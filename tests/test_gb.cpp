#include <catch2/catch_test_macros.hpp>

#include "repacker/cartridge/gb.h"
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

std::uint8_t header_sum(const std::vector<std::uint8_t>& rom) {
    std::uint8_t checksum = 0;
    for (std::size_t i = 0x134; i <= 0x14C; ++i) checksum = static_cast<std::uint8_t>(checksum - rom[i] - 1);
    return checksum;
}

std::uint16_t global_sum(const std::vector<std::uint8_t>& rom) {
    std::uint32_t sum = 0;
    for (std::size_t i = 0; i < rom.size(); ++i) {
        if (i != 0x14E && i != 0x14F) sum += rom[i];
    }
    return static_cast<std::uint16_t>(sum & 0xFFFFU);
}

std::vector<std::uint8_t> build_gameboy(std::size_t size = 0x8000) {
    std::vector<std::uint8_t> rom = testutil::pattern(size, 0x12345678U);
    const std::string title = "TEST GB";
    for (std::size_t i = 0; i < title.size(); ++i) rom[0x134 + i] = static_cast<std::uint8_t>(title[i]);
    rom[0x143] = 0x80; // CGB-compatible
    rom[0x144] = '0';
    rom[0x145] = '1';
    rom[0x146] = 0x03;
    rom[0x147] = 0x1B;
    rom[0x148] = size == 0x8000 ? 0x00 : 0x01;
    rom[0x149] = 0x03;
    rom[0x14A] = 0x01;
    rom[0x14B] = 0x33;
    rom[0x14C] = 0x02;
    rom[0x14D] = header_sum(rom);
    const std::uint16_t global = global_sum(rom);
    rom[0x14E] = static_cast<std::uint8_t>(global >> 8);
    rom[0x14F] = static_cast<std::uint8_t>(global);
    return rom;
}

} // namespace

TEST_CASE("Game Boy unpack exposes header metadata") {
    TempDir temp("gb");
    write_bytes(temp / "game.gb", build_gameboy());
    const fs::path out = temp / "out";
    repacker::unpack_gameboy(temp / "game.gb", out);

    const repacker::Json json = repacker::Json::parse(read_text(out / "header.json"));
    CHECK(json.get_string("format") == "gb");
    CHECK(json.get_string("title") == "TEST GB");
    CHECK(json.get_int("cgb_flag") == 0x80);
    CHECK(json.get_int("cartridge_type") == 0x1B);
    CHECK(json.get_int("rom_size_code") == 0);
    CHECK(json.get_int("global_checksum") == global_sum(build_gameboy()));
    CHECK(read_bytes(out / "rom.bin") == build_gameboy());
}

TEST_CASE("Game Boy repack recalculates header, global and ROM size code") {
    TempDir temp("gb-pack");
    write_bytes(temp / "game.gb", build_gameboy());
    const fs::path out = temp / "out";
    repacker::unpack_gameboy(temp / "game.gb", out);

    std::vector<std::uint8_t> rom = read_bytes(out / "rom.bin");
    rom[0x200] ^= 0xFF;
    write_bytes(out / "rom.bin", rom);

    const fs::path rebuilt = temp / "rebuilt.gb";
    repacker::pack_gameboy(out, rebuilt);
    const std::vector<std::uint8_t> bytes = read_bytes(rebuilt);
    CHECK(bytes.size() == 0x8000);
    CHECK(bytes[0x148] == 0x00);
    CHECK(bytes[0x14D] == header_sum(bytes));
    CHECK(static_cast<std::uint16_t>((bytes[0x14E] << 8) | bytes[0x14F]) == global_sum(bytes));
    CHECK(bytes[0x200] == rom[0x200]);
    CHECK(repacker::is_gameboy_image(repacker::ByteBuffer(bytes)));
}

TEST_CASE("Game Boy size code follows a 64 KiB ROM") {
    TempDir temp("gb-64k");
    write_bytes(temp / "game.gbc", build_gameboy(0x10000));
    const fs::path out = temp / "out";
    repacker::unpack_gameboy(temp / "game.gbc", out);
    const repacker::Json json = repacker::Json::parse(read_text(out / "header.json"));
    CHECK(json.get_int("rom_size_code") == 1);
    const fs::path rebuilt = temp / "rebuilt.gbc";
    repacker::pack_gameboy(out, rebuilt);
    CHECK(read_bytes(rebuilt)[0x148] == 0x01);
}

TEST_CASE("Game Boy detection covers files, folders and dispatch") {
    TempDir temp("gb-detect");
    write_bytes(temp / "game.gbc", build_gameboy());
    const auto file = repacker::detect_path(temp / "game.gbc");
    CHECK(file.console == repacker::Console::GameBoy);
    CHECK(file.kind == repacker::ContainerKind::CartridgeImage);

    const fs::path folder = temp / "folder";
    const auto unpacked = repacker::unpack_path(temp / "game.gbc", folder);
    CHECK(unpacked.detection.console == repacker::Console::GameBoy);
    const auto detected = repacker::detect_path(folder);
    CHECK(detected.console == repacker::Console::GameBoy);
    CHECK(detected.kind == repacker::ContainerKind::CartridgeFolder);

    const fs::path rebuilt = temp / "rebuilt.gb";
    const auto packed = repacker::pack_path(folder, rebuilt);
    CHECK(packed.detection.console == repacker::Console::GameBoy);
    CHECK(repacker::is_gameboy_image(repacker::ByteBuffer(read_bytes(rebuilt))));
}
