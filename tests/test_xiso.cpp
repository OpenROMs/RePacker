#include <catch2/catch_test_macros.hpp>

#include "repacker/disc/xiso.h"
#include "repacker/error.h"
#include "test_helpers.h"

#include <cstring>
#include <string>
#include <vector>

using testutil::TempDir;
using testutil::read_bytes;
using testutil::write_bytes;

namespace fs = std::filesystem;

TEST_CASE("XISO pack and unpack preserve a folder tree") {
    TempDir temp("xiso");
    const fs::path source = temp / "disc";
    const std::vector<std::uint8_t> system_area = testutil::pattern(0x10000, 0xFEEDFACEU);
    write_bytes(source / "system_area.bin", system_area);
    write_bytes(source / "default.xbe", testutil::pattern(0x4000, 0x1234ABCDU));
    write_bytes(source / "data/FILE.BIN", testutil::pattern(3000, 0x55555555U));
    write_bytes(source / "data/NESTED/ZERO.BIN", std::vector<std::uint8_t>{});
    fs::create_directories(source / "EMPTY");

    const fs::path image_path = temp / "game.xiso";
    repacker::pack_xiso(source, image_path);

    const std::vector<std::uint8_t> image = read_bytes(image_path);
    REQUIRE(image.size() >= 0x10800);
    CHECK(std::memcmp(image.data() + 0x10000, "MICROSOFT*XBOX*MEDIA", 20) == 0);
    CHECK(std::memcmp(image.data(), system_area.data(), system_area.size()) == 0);

    repacker::XisoImage parsed;
    parsed.parse(repacker::ByteBuffer::read_file(image_path));
    CHECK(parsed.find("default.xbe") != nullptr);
    CHECK(parsed.find("data") != nullptr);
    CHECK(parsed.find("data/FILE.BIN") != nullptr);
    CHECK(parsed.extract("default.xbe").to_vector() ==
          testutil::pattern(0x4000, 0x1234ABCDU));

    const fs::path unpacked = temp / "unpacked";
    repacker::unpack_xiso(image_path, unpacked);

    CHECK(read_bytes(unpacked / "default.xbe") == testutil::pattern(0x4000, 0x1234ABCDU));
    CHECK(read_bytes(unpacked / "data/FILE.BIN") == testutil::pattern(3000, 0x55555555U));
    CHECK(read_bytes(unpacked / "data/NESTED/ZERO.BIN").empty());
    CHECK(fs::is_directory(unpacked / "EMPTY"));
    CHECK(read_bytes(unpacked / "system_area.bin") == system_area);
    CHECK(fs::exists(unpacked / "repacker.json"));

    const fs::path rebuilt_path = temp / "rebuilt.xiso";
    repacker::pack_xiso(unpacked, rebuilt_path);
    CHECK(read_bytes(rebuilt_path) == image);
}

TEST_CASE("XISO rejects malformed images") {
    repacker::XisoImage image;
    CHECK_THROWS_AS(image.parse(repacker::ByteBuffer::zeros(0x2000)), repacker::Error);
    CHECK_FALSE(repacker::XisoImage::looks_like(repacker::ByteBuffer::zeros(0x10800)));
}
