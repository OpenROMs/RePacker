#include <catch2/catch_test_macros.hpp>

#include "repacker/cartridge/snes.h"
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

std::uint16_t independent_checksum(const std::vector<std::uint8_t>& rom, std::uint32_t base) {
    std::uint32_t sum = 0;
    for (std::uint8_t byte : rom) sum += byte;
    for (std::uint32_t i = 0; i < 4; ++i) sum -= rom[base + 0xDC + i];
    sum += 0x01FE;
    return static_cast<std::uint16_t>(sum & 0xFFFFU);
}

std::uint8_t map_mode_for(repacker::SnesMapping mapping) {
    switch (mapping) {
    case repacker::SnesMapping::LoROM: return 0x20;
    case repacker::SnesMapping::HiROM: return 0x21;
    case repacker::SnesMapping::ExLoROM: return 0x25;
    case repacker::SnesMapping::ExHiROM: return 0x35;
    }
    return 0x20;
}

std::vector<std::uint8_t> build_snes(repacker::SnesMapping mapping, std::size_t size) {
    std::vector<std::uint8_t> rom(size, 0);
    rom[0x1000] = 0xA5;
    rom[0x2000] = 0x5A;
    const std::uint32_t base = repacker::snes_header_offset(mapping);
    REQUIRE(base + 0xE0 <= size);
    const std::string title = "TEST SNES";
    for (std::size_t i = 0; i < 21; ++i) rom[base + 0xC0 + i] = 0x20;
    for (std::size_t i = 0; i < title.size(); ++i) {
        rom[base + 0xC0 + i] = static_cast<std::uint8_t>(title[i]);
    }
    rom[base + 0xD5] = map_mode_for(mapping);
    rom[base + 0xD6] = 0x02;
    rom[base + 0xD7] = repacker::snes_rom_size_code(static_cast<std::uint32_t>(size));
    rom[base + 0xD8] = 0x03;
    rom[base + 0xD9] = 0x01;
    rom[base + 0xDA] = 0x33;
    rom[base + 0xDB] = 0x00;
    const std::uint16_t checksum = independent_checksum(rom, base);
    const std::uint16_t complement = static_cast<std::uint16_t>(~checksum);
    rom[base + 0xDC] = static_cast<std::uint8_t>(complement);
    rom[base + 0xDD] = static_cast<std::uint8_t>(complement >> 8);
    rom[base + 0xDE] = static_cast<std::uint8_t>(checksum);
    rom[base + 0xDF] = static_cast<std::uint8_t>(checksum >> 8);
    return rom;
}

} // namespace

TEST_CASE("SNES detects LoROM, HiROM, Ex-LoROM and Ex-HiROM") {
    const std::pair<repacker::SnesMapping, std::size_t> cases[] = {
        {repacker::SnesMapping::LoROM, 0x80000},
        {repacker::SnesMapping::HiROM, 0x100000},
        {repacker::SnesMapping::ExLoROM, 0x800000},
        {repacker::SnesMapping::ExHiROM, 0x800000},
    };
    for (const auto& item : cases) {
        const std::vector<std::uint8_t> rom = build_snes(item.first, item.second);
        const repacker::SnesHeader header =
            repacker::detect_snes_header(repacker::ByteBuffer(rom));
        CHECK(header.mapping == item.first);
        CHECK(header.title == "TEST SNES");
        CHECK(header.map_mode == map_mode_for(item.first));
        CHECK(header.header_offset == repacker::snes_header_offset(item.first));
    }
}

TEST_CASE("SNES preserves and detects a 512-byte copier header") {
    const std::vector<std::uint8_t> rom = build_snes(repacker::SnesMapping::LoROM, 0x80000);
    std::vector<std::uint8_t> image = testutil::pattern(512, 0xDEADBEEFU);
    image.insert(image.end(), rom.begin(), rom.end());

    const repacker::SnesHeader header =
        repacker::detect_snes_header(repacker::ByteBuffer(image));
    CHECK(header.copier_header);
    CHECK(header.mapping == repacker::SnesMapping::LoROM);

    TempDir temp("snes-copier");
    write_bytes(temp / "game.smc", image);
    const fs::path out = temp / "out";
    repacker::unpack_snes(temp / "game.smc", out);
    CHECK(read_bytes(out / "copier_header.bin") ==
          std::vector<std::uint8_t>(image.begin(), image.begin() + 512));
    CHECK(read_bytes(out / "rom.bin") == rom);

    const fs::path rebuilt = temp / "rebuilt.smc";
    repacker::pack_snes(out, rebuilt);
    CHECK(read_bytes(rebuilt) == image);
}

TEST_CASE("SNES repack recalculates checksum, complement and ROM size") {
    TempDir temp("snes-pack");
    const std::vector<std::uint8_t> rom = build_snes(repacker::SnesMapping::LoROM, 0x80000);
    write_bytes(temp / "game.sfc", rom);
    const fs::path out = temp / "out";
    repacker::unpack_snes(temp / "game.sfc", out);

    std::vector<std::uint8_t> modified = read_bytes(out / "rom.bin");
    modified[0x1000] ^= 0xFF;
    write_bytes(out / "rom.bin", modified);

    const fs::path rebuilt = temp / "rebuilt.sfc";
    repacker::pack_snes(out, rebuilt);
    const std::vector<std::uint8_t> bytes = read_bytes(rebuilt);
    const std::uint32_t base = repacker::snes_header_offset(repacker::SnesMapping::LoROM);
    const std::uint16_t checksum = independent_checksum(bytes, base);
    const std::uint16_t complement = static_cast<std::uint16_t>(~checksum);
    CHECK(bytes.size() == 0x80000);
    CHECK(repacker::calculate_snes_checksum(repacker::ByteBuffer(bytes), base) == checksum);
    CHECK(bytes[base + 0xDE] == static_cast<std::uint8_t>(checksum));
    CHECK(bytes[base + 0xDF] == static_cast<std::uint8_t>(checksum >> 8));
    CHECK(bytes[base + 0xDC] == static_cast<std::uint8_t>(complement));
    CHECK(bytes[base + 0xDD] == static_cast<std::uint8_t>(complement >> 8));
    CHECK(bytes[base + 0xD7] == repacker::snes_rom_size_code(0x80000));
    CHECK(bytes[0x1000] == modified[0x1000]);
}

TEST_CASE("SNES detection covers files, folders and dispatch") {
    TempDir temp("snes-detect");
    const std::vector<std::uint8_t> rom = build_snes(repacker::SnesMapping::HiROM, 0x100000);
    write_bytes(temp / "game.sfc", rom);
    const auto file = repacker::detect_path(temp / "game.sfc");
    CHECK(file.console == repacker::Console::SNES);
    CHECK(file.kind == repacker::ContainerKind::CartridgeImage);
    CHECK(file.format == "snes");

    const fs::path folder = temp / "folder";
    const auto unpacked = repacker::unpack_path(temp / "game.sfc", folder);
    CHECK(unpacked.detection.console == repacker::Console::SNES);
    const auto detected = repacker::detect_path(folder);
    CHECK(detected.console == repacker::Console::SNES);
    CHECK(detected.kind == repacker::ContainerKind::CartridgeFolder);

    const fs::path rebuilt = temp / "rebuilt.sfc";
    const auto packed = repacker::pack_path(folder, rebuilt);
    CHECK(packed.detection.console == repacker::Console::SNES);
    CHECK(repacker::is_snes_image(repacker::ByteBuffer(read_bytes(rebuilt))));
}
