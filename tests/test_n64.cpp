#include <catch2/catch_test_macros.hpp>

#include "repacker/cartridge/n64.h"
#include "repacker/checksum.h"
#include "repacker/error.h"
#include "repacker/fingerprint.h"
#include "repacker/repacker.h"
#include "test_helpers.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

using testutil::TempDir;
using testutil::read_bytes;
using testutil::read_text;
using testutil::write_bytes;

namespace fs = std::filesystem;

namespace {

constexpr std::size_t kRomSize = 0x101000;

std::vector<std::uint8_t> make_ipl3_arbitrary() {
    return testutil::pattern(0xFC0, 0x12345678U);
}

std::vector<std::uint8_t> make_ipl3_for_cic(repacker::N64Cic cic) {
    std::vector<std::uint8_t> ipl3 = testutil::pattern(0xFBC, 0x5A5A5A5AU);
    std::vector<std::uint8_t> suffix;
    switch (cic) {
    case repacker::N64Cic::Cic6101: suffix = {0xEF, 0x95, 0x4E, 0x37}; break;
    case repacker::N64Cic::Cic6102: suffix = {0x84, 0xD5, 0x61, 0x7B}; break;
    case repacker::N64Cic::Cic6103: suffix = {0x8A, 0xAD, 0x8A, 0xBF}; break;
    case repacker::N64Cic::Cic6105: suffix = {0x82, 0x15, 0x46, 0xA1}; break;
    case repacker::N64Cic::Cic6106: suffix = {0xE0, 0x60, 0xC4, 0x39}; break;
    }
    ipl3.insert(ipl3.end(), suffix.begin(), suffix.end());
    return ipl3;
}

std::vector<std::uint8_t> build_canonical(const std::vector<std::uint8_t>& ipl3) {
    std::vector<std::uint8_t> rom(kRomSize, 0);
    rom[0] = 0x80;
    rom[1] = 0x37;
    rom[2] = 0x12;
    rom[3] = 0x40;
    rom[4] = 0x00;
    rom[5] = 0x00;
    rom[6] = 0x00;
    rom[7] = 0x0F;
    rom[8] = 0x80;
    rom[9] = 0x00;
    rom[10] = 0x04;
    rom[11] = 0x00;
    rom[12] = 0x00;
    rom[13] = 0x00;
    rom[14] = 0x14;
    rom[15] = 0x44;
    const std::string name = "TEST ROM";
    for (std::size_t i = 0; i < name.size(); ++i) rom[0x20 + i] = static_cast<std::uint8_t>(name[i]);
    rom[0x38] = 'N';
    rom[0x39] = 'I';
    rom[0x3A] = 'N';
    rom[0x3B] = 'T';
    rom[0x3C] = 'T';
    rom[0x3D] = 'E';
    rom[0x3E] = 0x45;
    rom[0x3F] = 0x00;
    for (std::size_t i = 0; i < ipl3.size(); ++i) rom[0x40 + i] = ipl3[i];
    const std::vector<std::uint8_t> payload = testutil::pattern(0x100000, 0x9ABCDEF0U);
    for (std::size_t i = 0; i < payload.size(); ++i) rom[0x1000 + i] = payload[i];
    return rom;
}

struct CrcExpectation {
    repacker::N64Cic cic;
    std::uint32_t crc1;
    std::uint32_t crc2;
};

const CrcExpectation kCrcExpectations[] = {
    {repacker::N64Cic::Cic6101, 0x4495AB2CU, 0x75821167U},
    {repacker::N64Cic::Cic6102, 0x4495AB2CU, 0x75821167U},
    {repacker::N64Cic::Cic6103, 0x22A82AB7U, 0x1CD2B089U},
    {repacker::N64Cic::Cic6105, 0x5D397596U, 0xD214F30DU},
    {repacker::N64Cic::Cic6106, 0x8411563AU, 0x63074CCEU},
};

} // namespace

TEST_CASE("N64 byte order detection normalizes z64, v64 and n64") {
    const std::vector<std::uint8_t> canonical = build_canonical(make_ipl3_arbitrary());
    CHECK(repacker::detect_n64_byte_order(repacker::ByteBuffer(canonical)) == "z64");

    const repacker::ByteBuffer v64 =
        repacker::convert_n64_from_z64(repacker::ByteBuffer(canonical), "v64");
    CHECK(repacker::detect_n64_byte_order(v64) == "v64");
    CHECK(repacker::normalize_n64_to_z64(v64).to_vector() == canonical);

    const repacker::ByteBuffer n64 =
        repacker::convert_n64_from_z64(repacker::ByteBuffer(canonical), "n64");
    CHECK(repacker::detect_n64_byte_order(n64) == "n64");
    CHECK(repacker::normalize_n64_to_z64(n64).to_vector() == canonical);

    CHECK_THROWS_AS(repacker::normalize_n64_to_z64(repacker::ByteBuffer::zeros(16)),
                    repacker::Error);
    CHECK_THROWS_AS(repacker::convert_n64_from_z64(repacker::ByteBuffer(canonical), "bad"),
                    repacker::Error);
}

TEST_CASE("N64 CIC detection recognizes all supported IPL3 CRCs") {
    const std::pair<repacker::N64Cic, std::uint32_t> targets[] = {
        {repacker::N64Cic::Cic6101, 0x6170A4A1U},
        {repacker::N64Cic::Cic6102, 0x90BB6CB5U},
        {repacker::N64Cic::Cic6103, 0x0B050EE0U},
        {repacker::N64Cic::Cic6105, 0x98BC2C86U},
        {repacker::N64Cic::Cic6106, 0xACC8580AU},
    };
    for (const auto& item : targets) {
        const std::vector<std::uint8_t> ipl3 = make_ipl3_for_cic(item.first);
        CHECK(repacker::crc32(ipl3.data(), ipl3.size()) == item.second);
        const std::vector<std::uint8_t> canonical = build_canonical(ipl3);
        CHECK(repacker::detect_n64_cic(repacker::ByteBuffer(canonical)) == item.first);
        CHECK(repacker::n64_cic_name(item.first) ==
              repacker::n64_cic_name(repacker::n64_cic_from_string(
                  "CIC-NUS-" + repacker::n64_cic_name(item.first))));
    }
}

TEST_CASE("N64 CRC1/CRC2 match independent reference values") {
    const std::vector<std::uint8_t> canonical = build_canonical(make_ipl3_arbitrary());
    for (const CrcExpectation& expected : kCrcExpectations) {
        const repacker::N64Checksum checksum =
            repacker::calculate_n64_crc(repacker::ByteBuffer(canonical), expected.cic);
        CHECK(checksum.crc1 == expected.crc1);
        CHECK(checksum.crc2 == expected.crc2);
    }
}

TEST_CASE("N64 unpack and repack preserve byte order and recalculate CRC") {
    const repacker::N64Cic cic = repacker::N64Cic::Cic6102;
    const std::vector<std::uint8_t> canonical = build_canonical(make_ipl3_for_cic(cic));

    for (const char* order_name : {"z64", "v64", "n64"}) {
        const std::string order = order_name;
        TempDir temp("n64-" + order);
        const repacker::ByteBuffer source =
            repacker::convert_n64_from_z64(repacker::ByteBuffer(canonical), order);
        const fs::path image = temp / ("game." + order);
        write_bytes(image, source.to_vector());

        const fs::path folder = temp / "out";
        repacker::unpack_n64(image, folder);
        const repacker::Json json = repacker::Json::parse(read_text(folder / "header.json"));
        CHECK(json.get_string("byte_order") == order);
        CHECK(json.get_string("cic") == "6102");
        CHECK(read_bytes(folder / "ipl3.bin") ==
              std::vector<std::uint8_t>(canonical.begin() + 0x40,
                                        canonical.begin() + 0x1000));
        CHECK(read_bytes(folder / "rom.bin") ==
              std::vector<std::uint8_t>(canonical.begin() + 0x1000, canonical.end()));

        std::vector<std::uint8_t> payload = read_bytes(folder / "rom.bin");
        payload[0] ^= 0xFF;
        write_bytes(folder / "rom.bin", payload);

        const fs::path rebuilt = temp / ("rebuilt." + order);
        repacker::pack_n64(folder, rebuilt);
        const std::vector<std::uint8_t> rebuilt_bytes = read_bytes(rebuilt);
        CHECK(repacker::detect_n64_byte_order(repacker::ByteBuffer(rebuilt_bytes)) == order);

        const repacker::ByteBuffer normalized = repacker::normalize_n64_to_z64(
            repacker::ByteBuffer(rebuilt_bytes));
        const repacker::N64Header header = repacker::parse_n64_header(normalized);
        const repacker::N64Checksum expected =
            repacker::calculate_n64_crc(normalized, cic);
        CHECK(header.crc1 == expected.crc1);
        CHECK(header.crc2 == expected.crc2);
        CHECK(normalized.slice(0x1000, 1).at(0) == payload[0]);

        const fs::path converted = temp / "converted.n64";
        repacker::pack_n64(folder, converted, "n64");
        CHECK(repacker::detect_n64_byte_order(repacker::ByteBuffer(read_bytes(converted))) ==
              "n64");
    }
}

TEST_CASE("N64 detection covers packed files and unpacked folders") {
    TempDir temp("n64-detect");
    const std::vector<std::uint8_t> canonical = build_canonical(make_ipl3_for_cic(
        repacker::N64Cic::Cic6102));
    for (const char* order_name : {"z64", "v64", "n64"}) {
        const std::string order = order_name;
        const fs::path image = temp / ("game." + order);
        write_bytes(image, repacker::convert_n64_from_z64(repacker::ByteBuffer(canonical), order)
                               .to_vector());
        const auto result = repacker::detect_path(image);
        CHECK(result.console == repacker::Console::N64);
        CHECK(result.kind == repacker::ContainerKind::CartridgeImage);
        CHECK(result.format == "n64");
    }

    const fs::path folder = temp / "out";
    repacker::unpack_n64(temp / "game.z64", folder);
    const auto result = repacker::detect_path(folder);
    CHECK(result.console == repacker::Console::N64);
    CHECK(result.kind == repacker::ContainerKind::CartridgeFolder);
    CHECK(result.confidence >= 98);
}

TEST_CASE("N64 dispatch round-trips through unpack_path and pack_path") {
    TempDir temp("n64-dispatch");
    const std::vector<std::uint8_t> canonical = build_canonical(make_ipl3_for_cic(
        repacker::N64Cic::Cic6103));
    write_bytes(temp / "game.z64", canonical);
    const fs::path folder = temp / "folder";
    const repacker::OperationResult unpacked =
        repacker::unpack_path(temp / "game.z64", folder);
    CHECK(unpacked.detection.console == repacker::Console::N64);
    CHECK(fs::exists(folder / "repacker.json"));

    const fs::path rebuilt = temp / "rebuilt.z64";
    const repacker::OperationResult packed = repacker::pack_path(folder, rebuilt);
    CHECK(packed.detection.console == repacker::Console::N64);
    CHECK(packed.bytes == read_bytes(rebuilt).size());
    CHECK(repacker::detect_n64_byte_order(repacker::ByteBuffer(read_bytes(rebuilt))) == "z64");
}
