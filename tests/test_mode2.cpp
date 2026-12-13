#include <catch2/catch_test_macros.hpp>

#include "repacker/disc/edcecc.h"
#include "repacker/disc/iso9660.h"
#include "repacker/disc/mode2.h"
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
using testutil::write_text;

namespace fs = std::filesystem;

namespace {

const char* kExpectedP =
    "da14007a22cfa99208db732458008ebdfb2e320b04000a5933ea69636b8d53239483c4834213560d"
    "f6686d85dffd0232508088c4d15f6903cce91a30255e0f7056c3fd2a3579e50bccddb8a85e61dc"
    "573359dcd20f32b1dc5528ad22b2478f7e580958b05ebdbb7e820b04f0dad933da19e3eb5d632314"
    "f394434243a60db6b8bdc5df0d523290d0f844d16fb9834c992a30a58eff705673ad6a35a9550b0c"
    "0de8e85ed18c57f38947bcf5b1";
const char* kExpectedQ =
    "30394e7588088946f11945ff05d3d9d4f00884d3f190ae7a689c366afda623326f049a1eeaa763a9"
    "0b7476cb553ad745f72bc84f7c1955311e2f5e5cbda0e4f4924dd8add4946b6e1a7f2ea013f370f6"
    "88d6d9bdedfb5660d0670c9472481de2db52a1f054aee56a";

std::string hex(const std::vector<std::uint8_t>& data, std::size_t offset, std::size_t length) {
    static const char* digits = "0123456789abcdef";
    std::string text;
    text.reserve(length * 2);
    for (std::size_t i = 0; i < length; ++i) {
        const std::uint8_t value = data[offset + i];
        text.push_back(digits[value >> 4]);
        text.push_back(digits[value & 0x0F]);
    }
    return text;
}

std::uint8_t bcd(std::uint32_t value) {
    return static_cast<std::uint8_t>(((value / 10) << 4) | (value % 10));
}

std::vector<std::uint8_t> wrap_iso(const std::vector<std::uint8_t>& iso) {
    REQUIRE(iso.size() % 2048 == 0);
    const std::size_t sectors = iso.size() / 2048;
    std::vector<std::uint8_t> raw(sectors * 2352, 0);
    for (std::size_t i = 0; i < sectors; ++i) {
        std::uint8_t* sector = raw.data() + i * 2352;
        const std::uint8_t sync[12] = {0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                       0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00};
        for (int j = 0; j < 12; ++j) sector[j] = sync[j];
        const std::uint32_t absolute = static_cast<std::uint32_t>(i) + 150;
        sector[12] = bcd(absolute / 4500);
        sector[13] = bcd((absolute / 75) % 60);
        sector[14] = bcd(absolute % 75);
        sector[15] = 0x02;
        const std::uint8_t subheader[8] = {0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08, 0x00};
        for (int j = 0; j < 8; ++j) sector[16 + j] = subheader[j];
        for (std::size_t j = 0; j < 2048; ++j) sector[24 + j] = iso[i * 2048 + j];
        repacker::compute_mode2_edcecc(sector);
    }
    return raw;
}

} // namespace

TEST_CASE("Mode2 EDC and ECC match the Yellow Book reference vector") {
    std::vector<std::uint8_t> sector(2352, 0);
    const std::uint8_t sync[12] = {0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                   0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00};
    for (int i = 0; i < 12; ++i) sector[i] = sync[i];
    sector[12] = 0x00;
    sector[13] = 0x02;
    sector[14] = 0x10;
    sector[15] = 0x02;
    for (int i = 0; i < 8; ++i) sector[16 + i] = static_cast<std::uint8_t>(0x10 + i);
    for (int i = 0; i < 2048; ++i) sector[24 + i] = static_cast<std::uint8_t>(i * 13 + 7);

    repacker::compute_mode2_edcecc(sector.data());
    CHECK(hex(sector, 2072, 4) == "2c7adbdd");
    CHECK(hex(sector, 2076, 172) == kExpectedP);
    CHECK(hex(sector, 2248, 104) == kExpectedQ);
}

TEST_CASE("Mode2 BIN/CUE detection, unpack and repack") {
    TempDir temp("mode2");
    write_bytes(temp / "iso-src/system_area.bin", std::vector<std::uint8_t>(0x8000, 0));
    write_text(temp / "iso-src/SYSTEM.CNF", "BOOT = cdrom:\\SLUS_000.01;1\r\n");
    write_bytes(temp / "iso-src/hello.bin", testutil::pattern(300, 0x13572468U));
    repacker::pack_iso9660(temp / "iso-src", temp / "game.iso");
    const std::vector<std::uint8_t> raw = wrap_iso(read_bytes(temp / "game.iso"));
    write_bytes(temp / "game.bin", raw);
    write_text(temp / "game.cue",
               "FILE \"game.bin\" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n");

    CHECK(repacker::is_mode2_2352(repacker::ByteBuffer(raw)));
    CHECK(repacker::is_mode2_cue(temp / "game.cue"));
    CHECK(repacker::mode2_cue_bin_path(temp / "game.cue") == temp / "game.bin");

    const auto cue_detection = repacker::detect_path(temp / "game.cue");
    CHECK(cue_detection.console == repacker::Console::PS1);
    CHECK(cue_detection.format == "mode2");
    const auto bin_detection = repacker::detect_path(temp / "game.bin");
    CHECK(bin_detection.console == repacker::Console::PS1);
    CHECK(bin_detection.format == "mode2");

    const fs::path out = temp / "out";
    repacker::unpack_path(temp / "game.cue", out);
    CHECK(read_text(out / "SYSTEM.CNF").find("BOOT =") != std::string::npos);
    CHECK(read_bytes(out / "HELLO.BIN") == testutil::pattern(300, 0x13572468U));
    const std::vector<std::uint8_t> metadata = read_bytes(out / "sectors.bin");
    CHECK(metadata.size() == (raw.size() / 2352) * 32);
    CHECK(read_text(out / "mode2.json").find("\"format\": \"mode2\"") != std::string::npos);
    const auto folder_detection = repacker::detect_path(out);
    CHECK(folder_detection.console == repacker::Console::PS1);
    CHECK(folder_detection.format == "mode2");

    std::vector<std::uint8_t> hello = read_bytes(out / "HELLO.BIN");
    hello[0] ^= 0xFF;
    write_bytes(out / "HELLO.BIN", hello);

    const fs::path rebuilt = temp / "rebuilt.bin";
    const auto packed = repacker::pack_path(out, rebuilt);
    CHECK(packed.detection.console == repacker::Console::PS1);
    CHECK(fs::exists(temp / "rebuilt.cue"));
    CHECK(repacker::is_mode2_2352(repacker::ByteBuffer(read_bytes(rebuilt))));

    const std::vector<std::uint8_t> rebuilt_raw = read_bytes(rebuilt);
    for (std::size_t i = 0; i < rebuilt_raw.size() / 2352; ++i) {
        std::vector<std::uint8_t> sector(rebuilt_raw.begin() + i * 2352,
                                         rebuilt_raw.begin() + (i + 1) * 2352);
        const std::string edc = hex(sector, 2072, 4);
        const std::string ecc = hex(sector, 2076, 276);
        repacker::compute_mode2_edcecc(sector.data());
        CHECK(hex(sector, 2072, 4) == edc);
        CHECK(hex(sector, 2076, 276) == ecc);
    }

    const fs::path second = temp / "second";
    repacker::unpack_mode2(rebuilt, second);
    CHECK(read_bytes(second / "HELLO.BIN") == hello);
}
