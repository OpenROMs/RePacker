#include <catch2/catch_test_macros.hpp>

#include "repacker/disc/iso9660.h"
#include "repacker/disc/xiso.h"
#include "repacker/fingerprint.h"
#include "test_helpers.h"

#include <cstdint>
#include <string>
#include <vector>

using repacker::Console;
using repacker::ContainerKind;
using testutil::TempDir;
using testutil::write_bytes;
using testutil::write_text;

namespace {

void put_u32be(std::vector<std::uint8_t>& data, std::size_t offset, std::uint32_t value) {
    data[offset] = static_cast<std::uint8_t>(value >> 24);
    data[offset + 1] = static_cast<std::uint8_t>(value >> 16);
    data[offset + 2] = static_cast<std::uint8_t>(value >> 8);
    data[offset + 3] = static_cast<std::uint8_t>(value);
}

void put_u32le(std::vector<std::uint8_t>& data, std::size_t offset, std::uint32_t value) {
    data[offset] = static_cast<std::uint8_t>(value);
    data[offset + 1] = static_cast<std::uint8_t>(value >> 8);
    data[offset + 2] = static_cast<std::uint8_t>(value >> 16);
    data[offset + 3] = static_cast<std::uint8_t>(value >> 24);
}

std::vector<std::uint8_t> minimal_nds() {
    std::vector<std::uint8_t> image(0x1000, 0);
    put_u32le(image, 0x20, 0x200);
    put_u32le(image, 0x2C, 0x100);
    put_u32le(image, 0x30, 0x400);
    put_u32le(image, 0x3C, 0x100);
    put_u32le(image, 0x40, 0x600);
    put_u32le(image, 0x44, 8);
    put_u32le(image, 0x48, 0x700);
    put_u32le(image, 0x4C, 8);
    put_u32le(image, 0x80, 0x1000);
    put_u32le(image, 0x84, 0x4000);
    image[0x00] = 'T';
    image[0x0C] = 'T';
    image[0x0D] = 'E';
    image[0x0E] = 'S';
    image[0x0F] = 'T';
    return image;
}

} // namespace

TEST_CASE("Detects PS1 and PS2 disc folders from SYSTEM.CNF") {
    TempDir ps1("ps1");
    write_text(ps1 / "SYSTEM.CNF", "BOOT = cdrom:\\SLUS_000.01;1\r\n");
    const auto result = repacker::detect_path(ps1.path());
    CHECK(result.console == Console::PS1);
    CHECK(result.kind == ContainerKind::DiscFolder);
    CHECK(result.format == "ps1");
    CHECK(result.confidence >= 90);

    TempDir ps2("ps2");
    write_text(ps2 / "SYSTEM.CNF", "BOOT2 = cdrom0:\\SLUS_200.01;1\r\nVER = 1.00\r\n");
    const auto ps2_result = repacker::detect_path(ps2.path());
    CHECK(ps2_result.console == Console::PS2);
    CHECK(ps2_result.format == "ps2");
    CHECK(ps2_result.confidence >= 90);
}

TEST_CASE("Detects PSP and PS3 disc folders") {
    TempDir psp("psp");
    write_bytes(psp / "PSP_GAME/PARAM.SFO", std::vector<std::uint8_t>(16, 0));
    write_bytes(psp / "UMD_DATA.BIN", std::vector<std::uint8_t>(16, 0));
    CHECK(repacker::detect_path(psp.path()).console == Console::PSP);

    TempDir ps3("ps3");
    write_bytes(ps3 / "PS3_GAME/PARAM.SFO", std::vector<std::uint8_t>(16, 0));
    write_bytes(ps3 / "PS3_DISC.SFB", std::vector<std::uint8_t>(16, 0));
    CHECK(repacker::detect_path(ps3.path()).console == Console::PS3);
}

TEST_CASE("Detects Xbox and Xbox 360 disc folders") {
    TempDir xbox("xbox");
    write_bytes(xbox / "default.xbe", std::vector<std::uint8_t>(16, 0));
    CHECK(repacker::detect_path(xbox.path()).console == Console::Xbox);

    TempDir x360("xbox360");
    write_bytes(x360 / "default.xex", std::vector<std::uint8_t>(16, 0));
    CHECK(repacker::detect_path(x360.path()).console == Console::Xbox360);
}

TEST_CASE("Detects GameCube and Wii by boot.bin magic") {
    TempDir gamecube("gamecube");
    std::vector<std::uint8_t> gc_boot(0x20, 0);
    put_u32be(gc_boot, 0x1C, 0xC2339F3DU);
    write_bytes(gamecube / "sys/boot.bin", gc_boot);
    write_bytes(gamecube / "sys/main.dol", std::vector<std::uint8_t>(0x40, 0));
    testutil::write_bytes(gamecube / "files/placeholder.bin",
                          std::vector<std::uint8_t>(4, 0));
    const auto gc_result = repacker::detect_path(gamecube.path());
    CHECK(gc_result.console == Console::GameCube);
    CHECK(gc_result.confidence >= 95);

    TempDir wii("wii");
    std::vector<std::uint8_t> wii_boot(0x20, 0);
    put_u32be(wii_boot, 0x18, 0x5D1C9EA3U);
    write_bytes(wii / "sys/boot.bin", wii_boot);
    write_bytes(wii / "sys/main.dol", std::vector<std::uint8_t>(0x40, 0));
    testutil::write_bytes(wii / "files/placeholder.bin", std::vector<std::uint8_t>(4, 0));
    CHECK(repacker::detect_path(wii.path()).console == Console::Wii);
}

TEST_CASE("Detects Wii U Loadiine and 3DS folders") {
    TempDir wiiu("wiiu");
    write_bytes(wiiu / "code/game.rpx", std::vector<std::uint8_t>(16, 0));
    testutil::write_bytes(wiiu / "content/placeholder.bin", std::vector<std::uint8_t>(4, 0));
    write_text(wiiu / "meta/meta.xml", "<menu/>");
    CHECK(repacker::detect_path(wiiu.path()).console == Console::WiiU);

    TempDir three_ds("3ds");
    testutil::write_bytes(three_ds / "exefs/code.bin", std::vector<std::uint8_t>(4, 0));
    testutil::write_bytes(three_ds / "romfs/placeholder.bin", std::vector<std::uint8_t>(4, 0));
    write_bytes(three_ds / "exheader.bin", std::vector<std::uint8_t>(0x400, 0));
    CHECK(repacker::detect_path(three_ds.path()).console == Console::Nintendo3DS);
}

TEST_CASE("Detects Dreamcast and Saturn boot headers") {
    TempDir dreamcast("dreamcast");
    write_text(dreamcast / "IP.BIN", "SEGA SEGAKATANA SEGA ENTERPRISES");
    CHECK(repacker::detect_path(dreamcast.path()).console == Console::Dreamcast);

    TempDir saturn("saturn");
    write_text(saturn / "IP.BIN", "SEGA SEGASATURN SEGA ENTERPRISES");
    CHECK(repacker::detect_path(saturn.path()).console == Console::Saturn);
}

TEST_CASE("Detects unpacked and packed Nintendo DS ROMs") {
    TempDir folder("nds-folder");
    write_bytes(folder / "header.bin", std::vector<std::uint8_t>(0x4000, 0));
    write_bytes(folder / "arm9.bin", std::vector<std::uint8_t>(0x100, 0));
    write_bytes(folder / "arm7.bin", std::vector<std::uint8_t>(0x100, 0));
    testutil::write_bytes(folder / "data/placeholder.bin", std::vector<std::uint8_t>(4, 0));
    const auto folder_result = repacker::detect_path(folder.path());
    CHECK(folder_result.console == Console::NDS);
    CHECK(folder_result.kind == ContainerKind::CartridgeFolder);

    TempDir image("nds-image");
    write_bytes(image / "game.nds", minimal_nds());
    const auto image_result = repacker::detect_path(image / "game.nds");
    CHECK(image_result.console == Console::NDS);
    CHECK(image_result.kind == ContainerKind::CartridgeImage);
    CHECK(image_result.format == "nds");
}

TEST_CASE("Detects ISO9660 images and identifies PS2 discs") {
    TempDir source("iso-source");
    write_text(source / "disc/SYSTEM.CNF", "BOOT2 = cdrom0:\\SLUS_200.01;1\r\n");
    testutil::write_bytes(source / "disc/README.TXT", "hello");
    const auto iso = source / "game.iso";
    repacker::pack_iso9660(source / "disc", iso);

    const auto result = repacker::detect_path(iso);
    CHECK(result.console == Console::PS2);
    CHECK(result.kind == ContainerKind::DiscImage);
    CHECK(result.format == "iso9660");
    CHECK(result.confidence >= 90);
}

TEST_CASE("Detects XISO images and identifies Xbox discs") {
    TempDir source("xiso-source");
    write_bytes(source / "disc/default.xbe", std::vector<std::uint8_t>(0x100, 0x90));
    testutil::write_bytes(source / "disc/data/placeholder.bin",
                          std::vector<std::uint8_t>(4, 0));
    const auto image = source / "game.xiso";
    repacker::pack_xiso(source / "disc", image);

    const auto result = repacker::detect_path(image);
    CHECK(result.console == Console::Xbox);
    CHECK(result.kind == ContainerKind::DiscImage);
    CHECK(result.format == "xiso");
    CHECK(result.confidence >= 90);
}

TEST_CASE("Detection JSON exposes stable fields") {
    TempDir folder("json");
    write_text(folder / "SYSTEM.CNF", "BOOT = cdrom:\\SLUS_000.01;1\r\n");
    const auto result = repacker::detect_path(folder.path());
    const auto json = repacker::detection_to_json(result);
    CHECK(json.get_string("console") == "PS1");
    CHECK(json.get_string("kind") == "disc-folder");
    CHECK(json.get_string("format") == "ps1");
    CHECK(json.get_int("confidence") >= 90);
    REQUIRE(json["evidence"].is_array());
    CHECK_FALSE(json["evidence"].as_array().empty());
}
