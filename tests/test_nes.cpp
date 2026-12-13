#include <catch2/catch_test_macros.hpp>

#include "repacker/cartridge/nes.h"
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

std::vector<std::uint8_t> build_ines1() {
    std::vector<std::uint8_t> header(16, 0);
    header[0] = 'N';
    header[1] = 'E';
    header[2] = 'S';
    header[3] = 0x1A;
    header[4] = 2; // 32 KiB PRG
    header[5] = 1; // 8 KiB CHR
    header[6] = 0x40 | 0x02 | 0x04 | 0x01; // mapper 4, battery, trainer, vertical
    header[7] = 0x00;
    header[8] = 1; // 8 KiB PRG RAM (legacy)
    header[9] = 0x00;
    const std::vector<std::uint8_t> trainer = testutil::pattern(512, 0x11111111U);
    const std::vector<std::uint8_t> prg = testutil::pattern(0x8000, 0x22222222U);
    const std::vector<std::uint8_t> chr = testutil::pattern(0x2000, 0x33333333U);
    const std::vector<std::uint8_t> misc = testutil::pattern(0x20, 0x44444444U);
    std::vector<std::uint8_t> image;
    image.insert(image.end(), header.begin(), header.end());
    image.insert(image.end(), trainer.begin(), trainer.end());
    image.insert(image.end(), prg.begin(), prg.end());
    image.insert(image.end(), chr.begin(), chr.end());
    image.insert(image.end(), misc.begin(), misc.end());
    return image;
}

std::vector<std::uint8_t> build_nes2() {
    std::vector<std::uint8_t> header(16, 0);
    header[0] = 'N';
    header[1] = 'E';
    header[2] = 'S';
    header[3] = 0x1A;
    header[4] = 4;  // 64 KiB PRG
    header[5] = 2;  // 16 KiB CHR
    header[6] = 0xE0; // mapper 30 low nibble
    header[7] = 0x10 | 0x08; // mapper high nibble 1, NES 2.0
    header[8] = 0x10; // submapper 1
    header[9] = 0x00;
    header[10] = 0x77; // PRG RAM + PRG NVRAM shift 7
    header[11] = 0x07; // CHR RAM shift 7
    header[12] = 1;    // PAL
    header[13] = 0;
    header[14] = 1;    // one miscellaneous ROM
    header[15] = 1;    // standard controllers
    const std::vector<std::uint8_t> prg = testutil::pattern(0x10000, 0x55555555U);
    const std::vector<std::uint8_t> chr = testutil::pattern(0x4000, 0x66666666U);
    const std::vector<std::uint8_t> misc = testutil::pattern(0x10, 0x77777777U);
    std::vector<std::uint8_t> image;
    image.insert(image.end(), header.begin(), header.end());
    image.insert(image.end(), prg.begin(), prg.end());
    image.insert(image.end(), chr.begin(), chr.end());
    image.insert(image.end(), misc.begin(), misc.end());
    return image;
}

} // namespace

TEST_CASE("iNES unpack exposes header, trainer, PRG, CHR and misc data") {
    TempDir temp("nes1");
    const std::vector<std::uint8_t> image = build_ines1();
    write_bytes(temp / "game.nes", image);

    const fs::path out = temp / "out";
    repacker::unpack_nes(temp / "game.nes", out);

    const repacker::Json json = repacker::Json::parse(read_text(out / "header.json"));
    CHECK(json.get_string("format") == "nes");
    CHECK(json.get_int("ines_version") == 1);
    CHECK(json.get_int("mapper") == 4);
    CHECK(json.get_string("mirroring") == "vertical");
    CHECK(json.get_bool("battery"));
    CHECK(json.get_bool("trainer"));
    CHECK_FALSE(json.get_bool("four_screen"));
    CHECK(json.get_int("prg_size") == 0x8000);
    CHECK(json.get_int("chr_size") == 0x2000);
    CHECK(json.get_int("misc_size") == 0x20);

    CHECK(read_bytes(out / "trainer.bin") == testutil::pattern(512, 0x11111111U));
    CHECK(read_bytes(out / "prg.bin") == testutil::pattern(0x8000, 0x22222222U));
    CHECK(read_bytes(out / "chr.bin") == testutil::pattern(0x2000, 0x33333333U));
    CHECK(read_bytes(out / "misc.bin") == testutil::pattern(0x20, 0x44444444U));
}

TEST_CASE("iNES repack preserves flags and payload after a PRG edit") {
    TempDir temp("nes1-pack");
    write_bytes(temp / "game.nes", build_ines1());
    const fs::path out = temp / "out";
    repacker::unpack_nes(temp / "game.nes", out);

    std::vector<std::uint8_t> prg = testutil::pattern(0x8000, 0x22222222U);
    prg[0] ^= 0xFF;
    write_bytes(out / "prg.bin", prg);

    const fs::path rebuilt = temp / "rebuilt.nes";
    repacker::pack_nes(out, rebuilt);
    const std::vector<std::uint8_t> bytes = read_bytes(rebuilt);
    const repacker::NesHeader header = repacker::parse_nes_header(repacker::ByteBuffer(bytes));

    CHECK(header.nes2 == false);
    CHECK(header.mapper == 4);
    CHECK(header.battery);
    CHECK(header.trainer);
    CHECK(header.mirroring_vertical);
    CHECK(header.prg_size == 0x8000);
    CHECK(header.chr_size == 0x2000);
    CHECK(bytes.size() == 16 + 512 + 0x8000 + 0x2000 + 0x20);
    CHECK(read_bytes(out / "trainer.bin") ==
          std::vector<std::uint8_t>(bytes.begin() + 16, bytes.begin() + 16 + 512));
    CHECK(std::vector<std::uint8_t>(bytes.begin() + 16 + 512,
                                    bytes.begin() + 16 + 512 + 0x8000) == prg);
    CHECK(read_bytes(out / "chr.bin") ==
          std::vector<std::uint8_t>(bytes.end() - 0x20 - 0x2000, bytes.end() - 0x20));
    CHECK(std::vector<std::uint8_t>(bytes.end() - 0x20, bytes.end()) ==
          testutil::pattern(0x20, 0x44444444U));
}

TEST_CASE("NES 2.0 fields survive unpack and repack") {
    TempDir temp("nes2");
    write_bytes(temp / "game.nes", build_nes2());
    const fs::path out = temp / "out";
    repacker::unpack_nes(temp / "game.nes", out);

    const repacker::Json json = repacker::Json::parse(read_text(out / "header.json"));
    CHECK(json.get_int("ines_version") == 2);
    CHECK(json.get_int("mapper") == 30);
    CHECK(json.get_int("submapper") == 1);
    CHECK(json.get_string("tv_system") == "pal");
    CHECK(json.get_int("prg_ram_shift") == 7);
    CHECK(json.get_int("prg_nvram_shift") == 7);
    CHECK(json.get_int("chr_ram_shift") == 7);
    CHECK(json.get_int("misc_rom_count") == 1);

    // Grow PRG by one 16 KiB unit; repack must update byte 4 and byte 9.
    std::vector<std::uint8_t> prg = read_bytes(out / "prg.bin");
    const std::vector<std::uint8_t> extra = testutil::pattern(0x4000, 0x88888888U);
    prg.insert(prg.end(), extra.begin(), extra.end());
    write_bytes(out / "prg.bin", prg);

    const fs::path rebuilt = temp / "rebuilt.nes";
    repacker::pack_nes(out, rebuilt);
    const std::vector<std::uint8_t> bytes = read_bytes(rebuilt);
    const repacker::NesHeader header = repacker::parse_nes_header(repacker::ByteBuffer(bytes));
    CHECK(header.nes2);
    CHECK(header.mapper == 30);
    CHECK(header.submapper == 1);
    CHECK(header.prg_size == 0x14000);
    CHECK(header.chr_size == 0x4000);
    CHECK(header.tv_system == "pal");
    CHECK(bytes[4] == 5);
    CHECK((bytes[9] & 0x0F) == 0);
}

TEST_CASE("NES 2.0 exponent-multiplier sizes round-trip") {
    TempDir temp("nes2-exponent");
    write_bytes(temp / "game.nes", build_nes2());
    const fs::path out = temp / "out";
    repacker::unpack_nes(temp / "game.nes", out);

    // 8 KiB is not a multiple of the 16 KiB PRG unit, so NES 2.0 must use
    // the exponent-multiplier notation (2^13 * 1).
    write_bytes(out / "prg.bin", testutil::pattern(0x2000, 0x99999999U));
    const fs::path rebuilt = temp / "rebuilt.nes";
    repacker::pack_nes(out, rebuilt);
    const std::vector<std::uint8_t> bytes = read_bytes(rebuilt);
    const repacker::NesHeader header = repacker::parse_nes_header(repacker::ByteBuffer(bytes));
    CHECK(header.prg_size == 0x2000);
    CHECK((bytes[9] & 0x0F) == 0x0F);
}

TEST_CASE("NES detection covers packed files and unpacked folders") {
    TempDir temp("nes-detect");
    write_bytes(temp / "game.nes", build_ines1());
    const auto file = repacker::detect_path(temp / "game.nes");
    CHECK(file.console == repacker::Console::NES);
    CHECK(file.kind == repacker::ContainerKind::CartridgeImage);

    const fs::path out = temp / "out";
    repacker::unpack_nes(temp / "game.nes", out);
    const auto folder = repacker::detect_path(out);
    CHECK(folder.console == repacker::Console::NES);
    CHECK(folder.kind == repacker::ContainerKind::CartridgeFolder);
    CHECK(folder.confidence >= 98);
}

TEST_CASE("NES dispatch round-trips through unpack_path and pack_path") {
    TempDir temp("nes-dispatch");
    write_bytes(temp / "game.nes", build_ines1());
    const fs::path folder = temp / "folder";
    const repacker::OperationResult unpacked =
        repacker::unpack_path(temp / "game.nes", folder);
    CHECK(unpacked.detection.console == repacker::Console::NES);
    CHECK(fs::exists(folder / "repacker.json"));

    const repacker::DetectionResult detected = repacker::detect_path(folder);
    CHECK(detected.console == repacker::Console::NES);
    CHECK(detected.kind == repacker::ContainerKind::CartridgeFolder);

    const fs::path rebuilt = temp / "rebuilt.nes";
    const repacker::OperationResult packed = repacker::pack_path(folder, rebuilt);
    CHECK(packed.detection.console == repacker::Console::NES);
    CHECK(packed.bytes == read_bytes(rebuilt).size());
    CHECK(repacker::is_ines_image(repacker::ByteBuffer(read_bytes(rebuilt))));
}
