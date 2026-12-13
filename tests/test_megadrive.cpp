#include <catch2/catch_test_macros.hpp>

#include "repacker/cartridge/megadrive.h"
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

void write_padded(std::vector<std::uint8_t>& data, std::size_t offset, std::size_t length,
                  const std::string& value) {
    for (std::size_t i = 0; i < length; ++i) {
        data[offset + i] = i < value.size() ? static_cast<std::uint8_t>(value[i]) : 0x20;
    }
}

std::uint16_t independent_checksum(const std::vector<std::uint8_t>& rom) {
    std::uint32_t sum = 0;
    std::size_t offset = 0x200;
    for (; offset + 1 < rom.size(); offset += 2) {
        sum += (static_cast<std::uint32_t>(rom[offset]) << 8) | rom[offset + 1];
    }
    if (offset < rom.size()) sum += static_cast<std::uint32_t>(rom[offset]) << 8;
    return static_cast<std::uint16_t>(sum & 0xFFFFU);
}

std::vector<std::uint8_t> build_megadrive(std::size_t size = 0x1000) {
    std::vector<std::uint8_t> rom = testutil::pattern(size, 0xDEADBEEFU);
    write_padded(rom, 0x100, 16, "SEGA MEGA DRIVE ");
    write_padded(rom, 0x110, 16, "(C)TEST 2026");
    write_padded(rom, 0x120, 48, "TEST DOMESTIC TITLE");
    write_padded(rom, 0x150, 48, "TEST OVERSEAS TITLE");
    write_padded(rom, 0x180, 14, "GM TEST-00");
    write_padded(rom, 0x1F0, 16, "JUE");
    rom[0x1B0] = 'R';
    rom[0x1B1] = 'A';
    rom[0x1B2] = 0xA0;
    rom[0x1B3] = 0x00;
    rom[0x1B4] = 0x00;
    rom[0x1B5] = 0x20;
    rom[0x1B6] = 0x00;
    rom[0x1B7] = 0x00;
    rom[0x1B8] = 0x00;
    rom[0x1B9] = 0x20;
    rom[0x1BA] = 0x03;
    rom[0x1BB] = 0xFF;
    rom[0x1A0] = 0;
    rom[0x1A1] = 0;
    rom[0x1A2] = 0;
    rom[0x1A3] = 0;
    const std::uint32_t end = static_cast<std::uint32_t>(size - 1);
    rom[0x1A4] = static_cast<std::uint8_t>(end >> 24);
    rom[0x1A5] = static_cast<std::uint8_t>(end >> 16);
    rom[0x1A6] = static_cast<std::uint8_t>(end >> 8);
    rom[0x1A7] = static_cast<std::uint8_t>(end);
    const std::uint16_t checksum = independent_checksum(rom);
    rom[0x18E] = static_cast<std::uint8_t>(checksum >> 8);
    rom[0x18F] = static_cast<std::uint8_t>(checksum);
    return rom;
}

} // namespace

TEST_CASE("Mega Drive unpack exposes header metadata and full ROM") {
    TempDir temp("md");
    const std::vector<std::uint8_t> rom = build_megadrive();
    write_bytes(temp / "game.md", rom);

    const fs::path out = temp / "out";
    repacker::unpack_megadrive(temp / "game.md", out);

    const repacker::Json json = repacker::Json::parse(read_text(out / "header.json"));
    CHECK(json.get_string("format") == "megadrive");
    CHECK(json.get_string("console_name") == "SEGA MEGA DRIVE");
    CHECK(json.get_string("title_domestic") == "TEST DOMESTIC TITLE");
    CHECK(json.get_string("title_overseas") == "TEST OVERSEAS TITLE");
    CHECK(json.get_string("serial") == "GM TEST-00");
    CHECK(json.get_string("region") == "JUE");
    const repacker::Json& sram = json["sram"];
    CHECK(sram.get_bool("present"));
    CHECK(sram.get_int("type") == 0xA0);
    CHECK(sram.get_int("start") == 0x200000);
    CHECK(sram.get_int("end") == 0x2003FF);
    CHECK(read_bytes(out / "rom.bin") == rom);
}

TEST_CASE("Mega Drive repack updates checksum and ROM end after a modification") {
    TempDir temp("md-pack");
    const std::vector<std::uint8_t> rom = build_megadrive();
    write_bytes(temp / "game.md", rom);
    const fs::path out = temp / "out";
    repacker::unpack_megadrive(temp / "game.md", out);

    std::vector<std::uint8_t> modified = read_bytes(out / "rom.bin");
    modified[0x300] ^= 0xFF;
    write_bytes(out / "rom.bin", modified);

    const fs::path rebuilt = temp / "rebuilt.md";
    repacker::pack_megadrive(out, rebuilt);
    const std::vector<std::uint8_t> bytes = read_bytes(rebuilt);
    const repacker::MegaDriveHeader header =
        repacker::parse_megadrive_header(repacker::ByteBuffer(bytes));

    CHECK(header.checksum == independent_checksum(bytes));
    CHECK(header.rom_end == bytes.size() - 1);
    CHECK(header.console_name == "SEGA MEGA DRIVE");
    CHECK(header.title_domestic == "TEST DOMESTIC TITLE");
    CHECK(header.serial == "GM TEST-00");
    CHECK(header.region == "JUE");
    CHECK(header.sram_present);
    CHECK(bytes[0x300] == modified[0x300]);
}

TEST_CASE("Mega Drive header.json edits are applied on repack") {
    TempDir temp("md-edit");
    write_bytes(temp / "game.md", build_megadrive());
    const fs::path out = temp / "out";
    repacker::unpack_megadrive(temp / "game.md", out);

    repacker::Json json = repacker::Json::parse(read_text(out / "header.json"));
    json.set("title_domestic", "HACKED TITLE");
    json.set("title_overseas", "HACKED OVERSEAS");
    json.set("region", "U");
    json["sram"].set("present", false);
    write_bytes(out / "header.json", json.dump(2) + "\n");

    const fs::path rebuilt = temp / "rebuilt.md";
    repacker::pack_megadrive(out, rebuilt);
    const std::vector<std::uint8_t> bytes = read_bytes(rebuilt);
    const repacker::MegaDriveHeader header =
        repacker::parse_megadrive_header(repacker::ByteBuffer(bytes));
    CHECK(header.title_domestic == "HACKED TITLE");
    CHECK(header.title_overseas == "HACKED OVERSEAS");
    CHECK(header.region == "U");
    CHECK_FALSE(header.sram_present);
    CHECK(header.checksum == independent_checksum(bytes));
    CHECK(header.rom_end == bytes.size() - 1);
}

TEST_CASE("Mega Drive detection covers md, gen and bin files") {
    TempDir temp("md-detect");
    const std::vector<std::uint8_t> rom = build_megadrive();
    for (const char* extension_name : {".md", ".gen", ".bin"}) {
        const std::string extension = extension_name;
        const fs::path image = temp / ("game" + extension);
        write_bytes(image, rom);
        const auto result = repacker::detect_path(image);
        CHECK(result.console == repacker::Console::MegaDrive);
        CHECK(result.kind == repacker::ContainerKind::CartridgeImage);
        CHECK(result.format == "megadrive");
    }

    write_bytes(temp / "random.bin", testutil::pattern(0x400, 0x12345678U));
    CHECK(repacker::detect_path(temp / "random.bin").console != repacker::Console::MegaDrive);

    const fs::path folder = temp / "out";
    repacker::unpack_megadrive(temp / "game.md", folder);
    const auto result = repacker::detect_path(folder);
    CHECK(result.console == repacker::Console::MegaDrive);
    CHECK(result.kind == repacker::ContainerKind::CartridgeFolder);
    CHECK(result.confidence >= 98);
}

TEST_CASE("Mega Drive dispatch round-trips through unpack_path and pack_path") {
    TempDir temp("md-dispatch");
    write_bytes(temp / "game.md", build_megadrive());
    const fs::path folder = temp / "folder";
    const repacker::OperationResult unpacked =
        repacker::unpack_path(temp / "game.md", folder);
    CHECK(unpacked.detection.console == repacker::Console::MegaDrive);
    CHECK(fs::exists(folder / "repacker.json"));

    const fs::path rebuilt = temp / "rebuilt.md";
    const repacker::OperationResult packed = repacker::pack_path(folder, rebuilt);
    CHECK(packed.detection.console == repacker::Console::MegaDrive);
    CHECK(packed.bytes == read_bytes(rebuilt).size());
    CHECK(repacker::is_megadrive_image(repacker::ByteBuffer(read_bytes(rebuilt))));
}
