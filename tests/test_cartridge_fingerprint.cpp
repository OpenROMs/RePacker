#include <catch2/catch_test_macros.hpp>

#include "repacker/fingerprint.h"
#include "test_helpers.h"

#include <cstdint>
#include <string>
#include <vector>

using testutil::TempDir;
using testutil::write_bytes;
using testutil::write_text;

namespace fs = std::filesystem;

namespace {

std::vector<std::uint8_t> minimal_nes() {
    std::vector<std::uint8_t> image(16 + 0x4000 + 0x2000, 0);
    image[0] = 'N';
    image[1] = 'E';
    image[2] = 'S';
    image[3] = 0x1A;
    image[4] = 1;
    image[5] = 1;
    return image;
}

std::vector<std::uint8_t> minimal_n64() {
    std::vector<std::uint8_t> image(0x1000, 0);
    image[0] = 0x80;
    image[1] = 0x37;
    image[2] = 0x12;
    image[3] = 0x40;
    return image;
}

std::vector<std::uint8_t> minimal_megadrive() {
    std::vector<std::uint8_t> image(0x400, 0);
    const std::string sega = "SEGA MEGA DRIVE ";
    for (std::size_t i = 0; i < sega.size(); ++i) {
        image[0x100 + i] = static_cast<std::uint8_t>(sega[i]);
    }
    return image;
}

} // namespace

TEST_CASE("Fingerprints NES files and unpacked folders") {
    TempDir temp("fp-nes");
    write_bytes(temp / "game.nes", minimal_nes());
    const auto file = repacker::detect_path(temp / "game.nes");
    CHECK(file.console == repacker::Console::NES);
    CHECK(file.kind == repacker::ContainerKind::CartridgeImage);
    CHECK(file.format == "nes");
    CHECK(file.confidence >= 99);

    const fs::path folder = temp / "folder";
    write_text(folder / "header.json", "{\"format\":\"nes\",\"console\":\"nes\"}");
    write_bytes(folder / "prg.bin", testutil::pattern(0x4000, 1));
    write_bytes(folder / "chr.bin", testutil::pattern(0x2000, 2));
    const auto detected = repacker::detect_path(folder);
    CHECK(detected.console == repacker::Console::NES);
    CHECK(detected.kind == repacker::ContainerKind::CartridgeFolder);
    CHECK(detected.confidence == 100);
}

TEST_CASE("Fingerprints N64 files and unpacked folders") {
    TempDir temp("fp-n64");
    write_bytes(temp / "game.z64", minimal_n64());
    const auto file = repacker::detect_path(temp / "game.z64");
    CHECK(file.console == repacker::Console::N64);
    CHECK(file.kind == repacker::ContainerKind::CartridgeImage);
    CHECK(file.format == "n64");
    CHECK(file.confidence >= 99);

    const fs::path folder = temp / "folder";
    write_text(folder / "header.json", "{\"format\":\"n64\",\"console\":\"n64\"}");
    write_bytes(folder / "ipl3.bin", testutil::pattern(0xFC0, 3));
    write_bytes(folder / "rom.bin", testutil::pattern(0x1000, 4));
    const auto detected = repacker::detect_path(folder);
    CHECK(detected.console == repacker::Console::N64);
    CHECK(detected.kind == repacker::ContainerKind::CartridgeFolder);
}

TEST_CASE("Fingerprints Mega Drive files and unpacked folders") {
    TempDir temp("fp-md");
    for (const char* extension_name : {".md", ".gen", ".bin"}) {
        const std::string extension = extension_name;
        const fs::path image = temp / ("game" + extension);
        write_bytes(image, minimal_megadrive());
        const auto result = repacker::detect_path(image);
        CHECK(result.console == repacker::Console::MegaDrive);
        CHECK(result.kind == repacker::ContainerKind::CartridgeImage);
        CHECK(result.format == "megadrive");
    }

    write_bytes(temp / "random.bin", testutil::pattern(0x400, 5));
    CHECK(repacker::detect_path(temp / "random.bin").console == repacker::Console::Unknown);

    const fs::path folder = temp / "folder";
    write_text(folder / "header.json",
               "{\"format\":\"megadrive\",\"console\":\"megadrive\","
               "\"console_name\":\"SEGA MEGA DRIVE\"}");
    write_bytes(folder / "rom.bin", minimal_megadrive());
    const auto detected = repacker::detect_path(folder);
    CHECK(detected.console == repacker::Console::MegaDrive);
    CHECK(detected.kind == repacker::ContainerKind::CartridgeFolder);
}

TEST_CASE("Cartridge detection JSON exposes console codes") {
    TempDir temp("fp-json");
    write_bytes(temp / "game.nes", minimal_nes());
    const auto json = repacker::detection_to_json(repacker::detect_path(temp / "game.nes"));
    CHECK(json.get_string("console") == "NES");
    CHECK(json.get_string("console_name") == "Nintendo Entertainment System (NES)");
    CHECK(json.get_string("kind") == "cartridge-image");
}
