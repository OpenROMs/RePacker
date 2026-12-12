#include <catch2/catch_test_macros.hpp>

#include "repacker/disc/iso9660.h"
#include "repacker/error.h"
#include "repacker/path_utils.h"
#include "test_helpers.h"

#include <cstring>
#include <string>
#include <vector>

using testutil::TempDir;
using testutil::read_bytes;
using testutil::read_text;
using testutil::write_bytes;
using testutil::write_text;

namespace fs = std::filesystem;

TEST_CASE("ISO9660 pack and unpack preserve a folder tree") {
    TempDir temp("iso9660");
    const fs::path source = temp / "disc";
    const std::vector<std::uint8_t> system_area = testutil::pattern(32768, 0xABCD1234U);
    write_bytes(source / "system_area.bin", system_area);
    write_text(source / "README.TXT", "OpenROM RePacker ISO test\n");
    write_text(source / "SYSTEM.CNF", "BOOT2 = cdrom0:\\SLUS_200.01;1\r\n");
    write_bytes(source / "DATA/BIN.DAT", testutil::pattern(5000, 0x11111111U));
    write_bytes(source / "DATA/SUB/ZERO.BIN", std::vector<std::uint8_t>{});
    fs::create_directories(source / "EMPTY");

    const fs::path image_path = temp / "game.iso";
    repacker::pack_iso9660(source, image_path);

    const std::vector<std::uint8_t> image = read_bytes(image_path);
    REQUIRE(image.size() >= 17 * 2048);
    CHECK(image[16 * 2048] == 1);
    CHECK(std::memcmp(image.data() + 16 * 2048 + 1, "CD001", 5) == 0);
    CHECK(std::memcmp(image.data(), system_area.data(), system_area.size()) == 0);

    repacker::Iso9660Image parsed;
    parsed.parse(repacker::ByteBuffer::read_file(image_path));
    CHECK(parsed.volume_id() == "REPACKER");
    CHECK(parsed.find("README.TXT") != nullptr);
    CHECK(parsed.find("DATA") != nullptr);
    CHECK(parsed.find("DATA/BIN.DAT") != nullptr);
    CHECK(parsed.extract("SYSTEM.CNF").to_string().find("BOOT2") != std::string::npos);

    const fs::path unpacked = temp / "unpacked";
    repacker::unpack_iso9660(image_path, unpacked);

    CHECK(read_text(unpacked / "README.TXT") == "OpenROM RePacker ISO test\n");
    CHECK(read_text(unpacked / "SYSTEM.CNF").find("BOOT2") != std::string::npos);
    CHECK(read_bytes(unpacked / "DATA/BIN.DAT") == testutil::pattern(5000, 0x11111111U));
    CHECK(read_bytes(unpacked / "DATA/SUB/ZERO.BIN").empty());
    CHECK(fs::is_directory(unpacked / "EMPTY"));
    CHECK(read_bytes(unpacked / "system_area.bin") == system_area);
    CHECK(fs::exists(unpacked / "repacker.json"));

    const fs::path rebuilt_path = temp / "rebuilt.iso";
    repacker::pack_iso9660(unpacked, rebuilt_path);
    CHECK(read_bytes(rebuilt_path) == image);
}

TEST_CASE("ISO9660 rejects malformed images") {
    repacker::Iso9660Image image;
    CHECK_THROWS_AS(image.parse(repacker::ByteBuffer::zeros(1024)), repacker::Error);
    CHECK_FALSE(repacker::Iso9660Image::looks_like(repacker::ByteBuffer::zeros(4096)));
}

TEST_CASE("ISO9660 unpack rejects unsafe paths") {
    // A hand-built ISO would be needed to forge traversal names; the writer
    // normalizes them away, so verify the helper directly.
    CHECK_THROWS_AS(repacker::safe_join("/tmp/root", "../escape"),
                    repacker::Error);
    CHECK_THROWS_AS(repacker::safe_join("/tmp/root", "/absolute"), repacker::Error);
}
