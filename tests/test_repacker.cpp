#include <catch2/catch_test_macros.hpp>

#include "repacker/error.h"
#include "repacker/log.h"
#include "repacker/repacker.h"
#include "test_helpers.h"

#include <functional>
#include <sstream>
#include <string>
#include <vector>

using testutil::TempDir;
using testutil::write_bytes;
using testutil::write_text;

namespace fs = std::filesystem;

namespace {

bool delegation_tool(const std::function<void()>& action, const std::string& expected) {
    try {
        action();
    } catch (const repacker::DelegationError& error) {
        return error.tool() == expected;
    }
    return false;
}

void make_ps3(TempDir& temp) {
    write_bytes(temp / "PS3_GAME/PARAM.SFO", std::vector<std::uint8_t>(8, 0));
    write_bytes(temp / "PS3_DISC.SFB", std::vector<std::uint8_t>(8, 0));
}

} // namespace

TEST_CASE("Pack dispatch delegates PS3, Wii U, 3DS, GameCube and Sega folders") {
    TempDir ps3("dispatch-ps3");
    make_ps3(ps3);
    CHECK(delegation_tool([&] { repacker::pack_path(ps3.path(), ps3 / "out.iso"); },
                          "pstools"));

    TempDir wiiu("dispatch-wiiu");
    write_bytes(wiiu / "code/game.rpx", std::vector<std::uint8_t>(4, 0));
    testutil::write_bytes(wiiu / "content/x.bin", std::vector<std::uint8_t>(4, 0));
    write_text(wiiu / "meta/meta.xml", "<menu/>");
    CHECK(delegation_tool([&] { repacker::pack_path(wiiu.path(), wiiu / "out.wud"); },
                          "wudtool"));

    TempDir three_ds("dispatch-3ds");
    testutil::write_bytes(three_ds / "exefs/code.bin", std::vector<std::uint8_t>(4, 0));
    testutil::write_bytes(three_ds / "romfs/x.bin", std::vector<std::uint8_t>(4, 0));
    write_bytes(three_ds / "exheader.bin", std::vector<std::uint8_t>(0x400, 0));
    CHECK(delegation_tool([&] { repacker::pack_path(three_ds.path(), three_ds / "out.3ds"); },
                          "d3dse"));

    TempDir gamecube("dispatch-gc");
    std::vector<std::uint8_t> boot(0x20, 0);
    boot[0x1C] = 0xC2;
    boot[0x1D] = 0x33;
    boot[0x1E] = 0x9F;
    boot[0x1F] = 0x3D;
    write_bytes(gamecube / "sys/boot.bin", boot);
    write_bytes(gamecube / "sys/main.dol", std::vector<std::uint8_t>(0x40, 0));
    testutil::write_bytes(gamecube / "files/x.bin", std::vector<std::uint8_t>(4, 0));
    CHECK(delegation_tool([&] { repacker::pack_path(gamecube.path(), gamecube / "out.iso"); },
                          "wit"));

    TempDir dreamcast("dispatch-dc");
    write_text(dreamcast / "IP.BIN", "SEGA SEGAKATANA SEGA ENTERPRISES");
    CHECK(delegation_tool([&] { repacker::pack_path(dreamcast.path(), dreamcast / "out.iso"); },
                          "gditools"));
}

TEST_CASE("Unpack refuses an already unpacked folder") {
    TempDir folder("already-unpacked");
    write_text(folder / "SYSTEM.CNF", "BOOT = cdrom:\\SLUS_000.01;1\r\n");
    CHECK_THROWS_AS(repacker::unpack_path(folder.path(), folder / "out"), repacker::Error);
}

TEST_CASE("Progress emits whole-percent lines") {
    std::ostringstream stream;
    repacker::Progress progress(stream, true);
    progress.set_total(4);
    progress.advance();
    progress.advance();
    progress.advance();
    progress.advance();
    progress.finish();
    const std::string output = stream.str();
    CHECK(output.find("Progress: 0%") != std::string::npos);
    CHECK(output.find("Progress: 25%") != std::string::npos);
    CHECK(output.find("Progress: 50%") != std::string::npos);
    CHECK(output.find("Progress: 75%") != std::string::npos);
    CHECK(output.find("Progress: 100%") != std::string::npos);
}
