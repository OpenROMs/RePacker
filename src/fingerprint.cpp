#include "repacker/fingerprint.h"

#include "repacker/cartridge/nds.h"
#include "repacker/cartridge/nes.h"
#include "repacker/cartridge/n64.h"
#include "repacker/cartridge/megadrive.h"
#include "repacker/cartridge/gb.h"
#include "repacker/cartridge/gba.h"
#include "repacker/cartridge/snes.h"
#include "repacker/error.h"
#include "repacker/path_utils.h"
#include "repacker/disc/gamecube.h"
#include "repacker/disc/mode2.h"
#include "repacker/disc/exefs.h"
#include "repacker/disc/romfs.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <set>

namespace repacker {
namespace {

constexpr std::size_t kProbeSize = 0x200000;
constexpr std::size_t kIsoPvdOffset = 16 * 2048;

ByteBuffer read_prefix(const fs::path& path, std::size_t maximum) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) throw Error("Cannot open file for reading: " + path.string());
    std::vector<std::uint8_t> data(maximum);
    stream.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(maximum));
    data.resize(static_cast<std::size_t>(stream.gcount()));
    return ByteBuffer(std::move(data));
}

bool exists_in(const fs::path& root, const std::string& relative) {
    std::error_code error;
    return fs::exists(root / from_generic_string(relative), error);
}

bool directory_in(const fs::path& root, const std::string& relative) {
    std::error_code error;
    return fs::is_directory(root / from_generic_string(relative), error);
}

bool contains_text(const ByteBuffer& buffer, const std::string& needle) {
    return buffer.to_string().find(needle) != std::string::npos;
}

bool file_contains(const fs::path& path, const std::string& needle, std::size_t maximum) {
    try {
        return contains_text(read_prefix(path, maximum), needle);
    } catch (const Error&) {
        return false;
    }
}

std::string extension_of(const fs::path& path) {
    return lowercase(path.extension().string());
}

void consider(DetectionResult& best, DetectionResult candidate) {
    if (candidate.confidence > best.confidence) best = std::move(candidate);
}

DetectionResult make_result(Console console, ContainerKind kind, const std::string& format,
                            const fs::path& path, int confidence,
                            std::vector<std::string> evidence) {
    DetectionResult result;
    result.console = console;
    result.kind = kind;
    result.format = format;
    result.path = to_generic_string(path);
    result.confidence = confidence;
    result.evidence = std::move(evidence);
    return result;
}

Console console_from_string(const std::string& value) {
    const std::string code = uppercase(value);
    if (code == "PS1" || code == "PLAYSTATION") return Console::PS1;
    if (code == "PS2" || code == "PLAYSTATION2") return Console::PS2;
    if (code == "PSP") return Console::PSP;
    if (code == "PS3") return Console::PS3;
    if (code == "XBOX") return Console::Xbox;
    if (code == "XBOX360" || code == "XBOX_360") return Console::Xbox360;
    if (code == "GC" || code == "GAMECUBE") return Console::GameCube;
    if (code == "WII") return Console::Wii;
    if (code == "WIIU" || code == "WII_U") return Console::WiiU;
    if (code == "3DS" || code == "N3DS" || code == "NINTENDO3DS") return Console::Nintendo3DS;
    if (code == "DREAMCAST" || code == "DC") return Console::Dreamcast;
    if (code == "SATURN") return Console::Saturn;
    if (code == "GB" || code == "GBC" || code == "GAMEBOY") return Console::GameBoy;
    if (code == "GBA") return Console::GBA;
    if (code == "SNES" || code == "SUPERNES" || code == "SFC") return Console::SNES;
    if (code == "NES" || code == "FAMICOM") return Console::NES;
    if (code == "N64" || code == "NINTENDO64") return Console::N64;
    if (code == "MEGADRIVE" || code == "GENESIS" || code == "MD") return Console::MegaDrive;
    if (code == "NDS" || code == "DS") return Console::NDS;
    if (code == "ISO9660") return Console::ISO9660;
    if (code == "XISO") return Console::XISO;
    return Console::Unknown;
}

bool any_rpx_in(const fs::path& code_dir) {
    std::error_code error;
    for (fs::directory_iterator it(code_dir, error), end; it != end; it.increment(error)) {
        if (error) return false;
        if (lowercase(it->path().extension().string()) == ".rpx") return true;
    }
    return false;
}

DetectionResult detect_folder(const fs::path& path) {
    DetectionResult best = make_result(Console::Unknown, ContainerKind::Unknown, "unknown", path,
                                       0, {});

    if (exists_in(path, "header.json")) {
        try {
            const Json header = Json::parse(read_text_file(path / "header.json"));
            const std::string format = header.get_string("format");
            const Console console = console_from_string(header.get_string("console"));
            if (format == "nds" || console == Console::NDS) {
                consider(best, make_result(Console::NDS, ContainerKind::CartridgeFolder, "nds",
                                           path, 100,
                                           {"header.json describes a Nintendo DS cartridge"}));
            } else if (format == "gb" || console == Console::GameBoy) {
                consider(best, make_result(Console::GameBoy, ContainerKind::CartridgeFolder, "gb",
                                           path, 100,
                                           {"header.json describes a Game Boy cartridge"}));
            } else if (format == "gba" || console == Console::GBA) {
                consider(best, make_result(Console::GBA, ContainerKind::CartridgeFolder, "gba",
                                           path, 100,
                                           {"header.json describes a Game Boy Advance cartridge"}));
            } else if (format == "snes" || console == Console::SNES) {
                consider(best, make_result(Console::SNES, ContainerKind::CartridgeFolder, "snes",
                                           path, 100,
                                           {"header.json describes a SNES cartridge"}));
            } else if (format == "nes" || console == Console::NES) {
                consider(best, make_result(Console::NES, ContainerKind::CartridgeFolder, "nes",
                                           path, 100,
                                           {"header.json describes a NES cartridge"}));
            } else if (format == "n64" || console == Console::N64) {
                consider(best, make_result(Console::N64, ContainerKind::CartridgeFolder, "n64",
                                           path, 100,
                                           {"header.json describes a Nintendo 64 cartridge"}));
            } else if (format == "megadrive" || format == "genesis" || format == "md" ||
                       console == Console::MegaDrive) {
                consider(best, make_result(Console::MegaDrive, ContainerKind::CartridgeFolder,
                                           "megadrive", path, 100,
                                           {"header.json describes a Mega Drive / Genesis cartridge"}));
            } else if (format == "exefs") {
                consider(best, make_result(Console::Nintendo3DS, ContainerKind::CartridgeFolder,
                                           "exefs", path, 100,
                                           {"header.json describes a Nintendo 3DS ExeFS"}));
            } else if (format == "romfs") {
                consider(best, make_result(Console::Nintendo3DS, ContainerKind::CartridgeFolder,
                                           "romfs", path, 100,
                                           {"header.json describes a Nintendo 3DS RomFS"}));
            }
        } catch (const Error&) {
        }
    }

    if (exists_in(path, "repacker.json")) {
        try {
            const Json metadata = Json::parse(read_text_file(path / "repacker.json"));
            const std::string format = metadata.get_string("format");
            const Console console = console_from_string(metadata.get_string("console"));
            if (format == "iso9660") {
                consider(best, make_result(console == Console::Unknown ? Console::ISO9660 : console,
                                           ContainerKind::DiscFolder, "iso9660", path, 100,
                                           {"repacker.json marks an unpacked ISO9660 disc"}));
            } else if (format == "xiso") {
                consider(best, make_result(Console::Xbox, ContainerKind::DiscFolder, "xiso", path,
                                           100,
                                           {"repacker.json marks an unpacked XDVDFS disc"}));
            } else if (format == "nds") {
                consider(best, make_result(Console::NDS, ContainerKind::CartridgeFolder, "nds",
                                           path, 100,
                                           {"repacker.json marks an unpacked Nintendo DS ROM"}));
            } else if (format == "gb") {
                consider(best, make_result(Console::GameBoy, ContainerKind::CartridgeFolder, "gb",
                                           path, 100,
                                           {"repacker.json marks an unpacked Game Boy ROM"}));
            } else if (format == "gba") {
                consider(best, make_result(Console::GBA, ContainerKind::CartridgeFolder, "gba",
                                           path, 100,
                                           {"repacker.json marks an unpacked GBA ROM"}));
            } else if (format == "snes") {
                consider(best, make_result(Console::SNES, ContainerKind::CartridgeFolder, "snes",
                                           path, 100,
                                           {"repacker.json marks an unpacked SNES ROM"}));
            } else if (format == "mode2") {
                const Console console = console_from_string(metadata.get_string("console"));
                consider(best, make_result(console == Console::Unknown ? Console::ISO9660 : console,
                                           ContainerKind::DiscFolder, "mode2", path, 100,
                                           {"repacker.json marks an unpacked Mode2/2352 disc"}));
            } else if (format == "exefs") {
                consider(best, make_result(Console::Nintendo3DS, ContainerKind::CartridgeFolder,
                                           "exefs", path, 100,
                                           {"repacker.json marks an unpacked 3DS ExeFS"}));
            } else if (format == "romfs") {
                consider(best, make_result(Console::Nintendo3DS, ContainerKind::CartridgeFolder,
                                           "romfs", path, 100,
                                           {"repacker.json marks an unpacked 3DS RomFS"}));
            } else if (format == "nes") {
                consider(best, make_result(Console::NES, ContainerKind::CartridgeFolder, "nes",
                                           path, 100,
                                           {"repacker.json marks an unpacked NES ROM"}));
            } else if (format == "n64") {
                consider(best, make_result(Console::N64, ContainerKind::CartridgeFolder, "n64",
                                           path, 100,
                                           {"repacker.json marks an unpacked Nintendo 64 ROM"}));
            } else if (format == "megadrive" || format == "genesis" || format == "md") {
                consider(best, make_result(Console::MegaDrive, ContainerKind::CartridgeFolder,
                                           "megadrive", path, 100,
                                           {"repacker.json marks an unpacked Mega Drive ROM"}));
            }
        } catch (const Error&) {
        }
    }

    if (exists_in(path, "header.bin") && exists_in(path, "arm9.bin") &&
        exists_in(path, "arm7.bin") && directory_in(path, "data")) {
        consider(best, make_result(Console::NDS, ContainerKind::CartridgeFolder, "nds", path, 98,
                                   {"header.bin + arm9.bin + arm7.bin + data/"}));
    }
    if (exists_in(path, "header.json") && exists_in(path, "rom.bin")) {
        try {
            const Json header = Json::parse(read_text_file(path / "header.json"));
            const std::string format = header.get_string("format");
            if (format == "gb") {
                consider(best, make_result(Console::GameBoy, ContainerKind::CartridgeFolder, "gb",
                                           path, 90, {"header.json + rom.bin (Game Boy)"}));
            } else if (format == "gba") {
                consider(best, make_result(Console::GBA, ContainerKind::CartridgeFolder, "gba",
                                           path, 90,
                                           {"header.json + rom.bin (Game Boy Advance)"}));
            } else if (format == "snes") {
                consider(best, make_result(Console::SNES, ContainerKind::CartridgeFolder, "snes",
                                           path, 90, {"header.json + rom.bin (SNES)"}));
            }
        } catch (const Error&) {
        }
    }
    if (exists_in(path, "header.json") && exists_in(path, "prg.bin") &&
        exists_in(path, "chr.bin")) {
        consider(best, make_result(Console::NES, ContainerKind::CartridgeFolder, "nes", path, 98,
                                   {"header.json + prg.bin + chr.bin"}));
    }
    if (exists_in(path, "header.json") && exists_in(path, "ipl3.bin") &&
        exists_in(path, "rom.bin")) {
        consider(best, make_result(Console::N64, ContainerKind::CartridgeFolder, "n64", path, 98,
                                   {"header.json + ipl3.bin + rom.bin"}));
    }
    if (exists_in(path, "header.json") && exists_in(path, "rom.bin")) {
        try {
            const Json header = Json::parse(read_text_file(path / "header.json"));
            if (uppercase(header.get_string("console_name")).find("SEGA") == 0) {
                consider(best, make_result(Console::MegaDrive, ContainerKind::CartridgeFolder,
                                           "megadrive", path, 90,
                                           {"header.json + rom.bin with SEGA console name"}));
            }
        } catch (const Error&) {
        }
    }

    if (exists_in(path, "SYSTEM.CNF")) {
        try {
            const std::string text =
                uppercase(read_prefix(path / "SYSTEM.CNF", 4096).to_string());
            if (text.find("BOOT2") != std::string::npos) {
                consider(best, make_result(Console::PS2, ContainerKind::DiscFolder, "ps2", path, 97,
                                           {"SYSTEM.CNF contains BOOT2 ="}));
            } else if (text.find("BOOT") != std::string::npos) {
                consider(best, make_result(Console::PS1, ContainerKind::DiscFolder, "ps1", path, 96,
                                           {"SYSTEM.CNF contains BOOT ="}));
            }
        } catch (const Error&) {
        }
    }

    if (exists_in(path, "PSP_GAME/PARAM.SFO") && exists_in(path, "UMD_DATA.BIN")) {
        consider(best, make_result(Console::PSP, ContainerKind::DiscFolder, "psp", path, 98,
                                   {"PSP_GAME/PARAM.SFO + UMD_DATA.BIN"}));
    }
    if (exists_in(path, "PS3_GAME/PARAM.SFO") && exists_in(path, "PS3_DISC.SFB")) {
        consider(best, make_result(Console::PS3, ContainerKind::DiscFolder, "ps3", path, 98,
                                   {"PS3_GAME/PARAM.SFO + PS3_DISC.SFB"}));
    }

    if (exists_in(path, "default.xbe")) {
        consider(best, make_result(Console::Xbox, ContainerKind::DiscFolder, "xbox", path, 97,
                                   {"default.xbe"}));
    }
    if (exists_in(path, "default.xex")) {
        consider(best, make_result(Console::Xbox360, ContainerKind::DiscFolder, "xbox360", path,
                                   97, {"default.xex"}));
    }

    if (exists_in(path, "sys/boot.bin") && exists_in(path, "sys/main.dol") &&
        directory_in(path, "files")) {
        try {
            const ByteBuffer boot = read_prefix(path / "sys" / "boot.bin", 0x20);
            if (boot.size() >= 0x20 && boot.read_u32be(0x1C) == 0xC2339F3D) {
                consider(best, make_result(Console::GameCube, ContainerKind::DiscFolder,
                                           "gamecube", path, 99,
                                           {"sys/boot.bin magic 0xC2339F3D"}));
            } else if (boot.size() >= 0x1C && boot.read_u32be(0x18) == 0x5D1C9EA3) {
                consider(best, make_result(Console::Wii, ContainerKind::DiscFolder, "wii", path,
                                           99, {"sys/boot.bin magic 0x5D1C9EA3"}));
            } else {
                consider(best, make_result(Console::GameCube, ContainerKind::DiscFolder,
                                           "gamecube", path, 60,
                                           {"GameCube/Wii folder layout, unknown boot magic"}));
            }
        } catch (const Error&) {
        }
    }

    if (directory_in(path, "code") && directory_in(path, "content") &&
        (exists_in(path, "meta/meta.xml") || directory_in(path, "meta")) &&
        any_rpx_in(path / "code")) {
        consider(best, make_result(Console::WiiU, ContainerKind::DiscFolder, "wiiu", path, 98,
                                   {"code/*.rpx + content/ + meta/"}));
    }

    if (directory_in(path, "exefs") && directory_in(path, "romfs") &&
        exists_in(path, "exheader.bin")) {
        consider(best, make_result(Console::Nintendo3DS, ContainerKind::DiscFolder, "3ds", path,
                                   98, {"exefs/ + romfs/ + exheader.bin"}));
    } else if (directory_in(path, "exefs") && exists_in(path, "exheader.bin")) {
        consider(best, make_result(Console::Nintendo3DS, ContainerKind::DiscFolder, "3ds", path,
                                   75, {"exefs/ + exheader.bin"}));
    }

    if (exists_in(path, "1ST_READ.BIN")) {
        consider(best, make_result(Console::Dreamcast, ContainerKind::DiscFolder, "dreamcast", path,
                                   90, {"1ST_READ.BIN"}));
    }
    if (exists_in(path, "IP.BIN")) {
        if (file_contains(path / "IP.BIN", "SEGA SEGASATURN", 0x100)) {
            consider(best, make_result(Console::Saturn, ContainerKind::DiscFolder, "saturn", path,
                                       99, {"IP.BIN starts with SEGA SEGASATURN"}));
        } else if (file_contains(path / "IP.BIN", "SEGA SEGAKATANA", 0x100)) {
            consider(best, make_result(Console::Dreamcast, ContainerKind::DiscFolder, "dreamcast",
                                       path, 98, {"IP.BIN starts with SEGA SEGAKATANA"}));
        }
    }
    if (best.console == Console::Unknown || best.console == Console::Dreamcast) {
        for (const fs::path& entry : list_directory(path)) {
            if (!fs::is_regular_file(entry)) continue;
            const std::string name = uppercase(entry.filename().string());
            if (name != "0.BIN" && name != "BOOT.BIN" && name != "IP.BIN") continue;
            if (file_contains(entry, "SEGA SEGASATURN", 0x100)) {
                consider(best, make_result(Console::Saturn, ContainerKind::DiscFolder, "saturn",
                                           path, 97,
                                           {"boot header contains SEGA SEGASATURN"}));
                break;
            }
        }
    }

    return best;
}

Console iso9660_console_from_prefix(const ByteBuffer& prefix) {
    if (prefix.size() >= kIsoPvdOffset + 2048 && prefix.at(kIsoPvdOffset) == 1 &&
        prefix.starts_with(kIsoPvdOffset + 1, "CD001")) {
        const std::size_t root = kIsoPvdOffset + 156;
        if (root + 34 <= prefix.size()) {
            const std::uint32_t extent = prefix.read_u32le(root + 2);
            const std::uint32_t size = prefix.read_u32le(root + 10);
            const std::uint64_t begin = static_cast<std::uint64_t>(extent) * 2048;
            if (begin + size <= prefix.size()) {
                std::size_t position = static_cast<std::size_t>(begin);
                const std::size_t end = position + size;
                while (position < end) {
                    const std::uint8_t length = prefix.at(position);
                    if (length == 0) {
                        position = ((position - static_cast<std::size_t>(begin)) / 2048 + 1) * 2048 +
                                   static_cast<std::size_t>(begin);
                        continue;
                    }
                    if (position + length > end) break;
                    const std::uint8_t name_length = prefix.at(position + 32);
                    std::string name;
                    for (std::size_t i = 0; i < name_length; ++i) {
                        name.push_back(static_cast<char>(prefix.at(position + 33 + i)));
                    }
                    const std::size_t version = name.find(';');
                    if (version != std::string::npos) name.resize(version);
                    if (name == "SYSTEM.CNF") {
                        const std::uint32_t file_extent = prefix.read_u32le(position + 2);
                        const std::uint32_t file_size = prefix.read_u32le(position + 10);
                        const std::uint64_t file_begin =
                            static_cast<std::uint64_t>(file_extent) * 2048;
                        if (file_begin + file_size <= prefix.size()) {
                            const std::string text = uppercase(
                                prefix.slice(static_cast<std::size_t>(file_begin), file_size)
                                    .to_string());
                            if (text.find("BOOT2") != std::string::npos) return Console::PS2;
                            if (text.find("BOOT") != std::string::npos) return Console::PS1;
                        }
                        break;
                    }
                    position += length;
                }
            }
        }
    }
    const std::string text = uppercase(prefix.to_string());
    if (text.find("BOOT2 =") != std::string::npos || text.find("BOOT2=") != std::string::npos) {
        return Console::PS2;
    }
    if (text.find("BOOT =") != std::string::npos || text.find("BOOT=") != std::string::npos) {
        return Console::PS1;
    }
    return Console::Unknown;
}

DetectionResult detect_file(const fs::path& path) {
    const std::string extension = extension_of(path);
    const ByteBuffer prefix = read_prefix(path, kProbeSize);
    DetectionResult best = make_result(Console::Unknown, ContainerKind::Unknown, "unknown", path,
                                       0, {});

    if (extension == ".nds" || extension == ".srl") {
        if (is_nds_image(prefix)) {
            consider(best, make_result(Console::NDS, ContainerKind::CartridgeImage, "nds", path,
                                       99, {"Nintendo DS header offsets are consistent"}));
        } else {
            consider(best, make_result(Console::NDS, ContainerKind::CartridgeImage, "nds", path,
                                       70, {".nds extension"}));
        }
    }

    if (extension == ".gb" || extension == ".gbc") {
        if (is_gameboy_image(prefix)) {
            consider(best, make_result(Console::GameBoy, ContainerKind::CartridgeImage, "gb",
                                       path, 99, {"Game Boy header checksum"}));
        } else {
            consider(best, make_result(Console::GameBoy, ContainerKind::CartridgeImage, "gb",
                                       path, 70, {"Game Boy ROM extension"}));
        }
    }

    if (extension == ".gba") {
        if (is_gba_image(prefix)) {
            consider(best, make_result(Console::GBA, ContainerKind::CartridgeImage, "gba", path,
                                       99, {"GBA fixed byte and complement checksum"}));
        } else {
            consider(best, make_result(Console::GBA, ContainerKind::CartridgeImage, "gba", path,
                                       70, {"GBA ROM extension"}));
        }
    }

    if (extension == ".sfc" || extension == ".smc" || extension == ".fig") {
        const ByteBuffer snes_prefix = read_prefix(path, 0x500000);
        try {
            const SnesHeader header = detect_snes_header(snes_prefix);
            consider(best, make_result(Console::SNES, ContainerKind::CartridgeImage, "snes", path,
                                       99,
                                       {std::string("SNES ") +
                                            snes_mapping_name(header.mapping) + " header",
                                        header.copier_header ? "512-byte copier header"
                                                             : "header at 0x" +
                                                                   std::to_string(header.header_offset)}));
        } catch (const Error&) {
            consider(best, make_result(Console::SNES, ContainerKind::CartridgeImage, "snes", path,
                                       60, {"SNES ROM extension"}));
        }
    }

    if (extension == ".nes" || is_ines_image(prefix)) {
        if (is_ines_image(prefix)) {
            try {
                const NesHeader header = parse_nes_header(prefix);
                consider(best, make_result(Console::NES, ContainerKind::CartridgeImage, "nes",
                                           path, 99,
                                           {header.nes2 ? "NES 2.0 header" : "iNES header",
                                            "NES\x1A magic"}));
            } catch (const Error&) {
                consider(best, make_result(Console::NES, ContainerKind::CartridgeImage, "nes",
                                           path, 80, {"NES\x1A magic"}));
            }
        } else {
            consider(best, make_result(Console::NES, ContainerKind::CartridgeImage, "nes", path,
                                       70, {".nes extension"}));
        }
    }

    if (extension == ".z64" || extension == ".n64" || extension == ".v64" ||
        is_n64_image(prefix)) {
        const std::string order = detect_n64_byte_order(prefix);
        if (!order.empty()) {
            consider(best, make_result(Console::N64, ContainerKind::CartridgeImage, "n64", path,
                                       99, {"N64 " + order + " byte order magic"}));
        } else {
            consider(best, make_result(Console::N64, ContainerKind::CartridgeImage, "n64", path,
                                       70, {"N64 ROM extension"}));
        }
    }

    if (extension == ".cue" && is_mode2_cue(path)) {
        try {
            const ByteBuffer bin_prefix = read_prefix(mode2_cue_bin_path(path), kProbeSize);
            if (is_mode2_2352(bin_prefix)) {
                const std::string text = bin_prefix.to_string();
                Console console = Console::ISO9660;
                if (text.find("BOOT2 =") != std::string::npos) console = Console::PS2;
                else if (text.find("BOOT =") != std::string::npos) console = Console::PS1;
                consider(best, make_result(console, ContainerKind::DiscImage, "mode2", path, 99,
                                           {"CUE MODE2/2352 track",
                                            console == Console::PS2 ? "SYSTEM.CNF BOOT2 ="
                                                                    : "SYSTEM.CNF BOOT ="}));
            }
        } catch (const Error&) {
        }
    }

    if (extension == ".bin" && is_mode2_2352(prefix)) {
        const std::string text = prefix.to_string();
        Console console = Console::ISO9660;
        if (text.find("BOOT2 =") != std::string::npos) console = Console::PS2;
        else if (text.find("BOOT =") != std::string::npos) console = Console::PS1;
        consider(best, make_result(console, ContainerKind::DiscImage, "mode2", path, 99,
                                   {"raw Mode2/2352 sectors",
                                    console == Console::PS2 ? "SYSTEM.CNF BOOT2 ="
                                                            : "SYSTEM.CNF BOOT ="}));
    }

    if ((extension == ".exefs" || extension == ".exefs.bin") && is_exefs_image(prefix)) {
        consider(best, make_result(Console::Nintendo3DS, ContainerKind::CartridgeImage, "exefs",
                                   path, 99, {"ExeFS header"}));
    }
    if ((extension == ".romfs" || extension == ".romfs.bin") && is_romfs_image(prefix)) {
        consider(best, make_result(Console::Nintendo3DS, ContainerKind::CartridgeImage, "romfs",
                                   path, 99, {"IVFC/RomFS header"}));
    }

    if (extension == ".md" || extension == ".gen" ||
        (extension == ".bin" && is_megadrive_image(prefix))) {
        if (is_megadrive_image(prefix)) {
            consider(best, make_result(Console::MegaDrive, ContainerKind::CartridgeImage,
                                       "megadrive", path, 99,
                                       {"SEGA header at 0x100"}));
        } else {
            consider(best, make_result(Console::MegaDrive, ContainerKind::CartridgeImage,
                                       "megadrive", path, 60,
                                       {"Mega Drive ROM extension"}));
        }
    }

    if ((extension == ".iso" || extension == ".gcm") && is_gamecube_image(prefix)) {
        consider(best, make_result(Console::GameCube, ContainerKind::DiscImage, "gamecube", path,
                                   99, {"GameCube boot.bin magic 0xC2339F3D"}));
    }

    if (extension == ".iso" || extension == ".xiso" || extension == ".gcm") {
        const bool xiso_magic = prefix.size() >= 0x10800 && prefix.starts_with(0x10000,
                                                                               "MICROSOFT*XBOX*MEDIA");
        const bool iso_magic = prefix.size() >= kIsoPvdOffset + 2048 &&
                               prefix.at(kIsoPvdOffset) == 1 &&
                               prefix.starts_with(kIsoPvdOffset + 1, "CD001");
        if (xiso_magic || extension == ".xiso") {
            const bool xbe = prefix.to_string().find("default.xbe") != std::string::npos;
            consider(best, make_result(Console::Xbox, ContainerKind::DiscImage, "xiso", path,
                                       xbe ? 99 : 95,
                                       {xiso_magic ? "XDVDFS magic MICROSOFT*XBOX*MEDIA"
                                                   : ".xiso extension",
                                        xbe ? "root contains default.xbe" : "Xbox disc image"}));
        } else if (iso_magic) {
            Console console = Console::Unknown;
            try {
                console = iso9660_console_from_prefix(prefix);
            } catch (const Error&) {
                console = Console::Unknown;
            }
            std::vector<std::string> evidence = {"ISO9660 primary volume descriptor"};
            if (console == Console::PS1) evidence.push_back("SYSTEM.CNF contains BOOT =");
            if (console == Console::PS2) evidence.push_back("SYSTEM.CNF contains BOOT2 =");
            consider(best, make_result(console == Console::Unknown ? Console::ISO9660 : console,
                                       ContainerKind::DiscImage, "iso9660", path,
                                       console == Console::Unknown ? 90 : 97, evidence));
        } else if (extension == ".iso" || extension == ".gcm") {
            consider(best, make_result(Console::Unknown, ContainerKind::DiscImage, "unknown", path,
                                       30, {"unrecognized disc image"}));
        }
    }

    return best;
}

} // namespace

std::string console_code(Console console) {
    switch (console) {
    case Console::Unknown: return "Unknown";
    case Console::PS1: return "PS1";
    case Console::PS2: return "PS2";
    case Console::PSP: return "PSP";
    case Console::PS3: return "PS3";
    case Console::Xbox: return "Xbox";
    case Console::Xbox360: return "Xbox360";
    case Console::GameCube: return "GameCube";
    case Console::Wii: return "Wii";
    case Console::WiiU: return "WiiU";
    case Console::Nintendo3DS: return "3DS";
    case Console::Dreamcast: return "Dreamcast";
    case Console::Saturn: return "Saturn";
    case Console::GameBoy: return "GB";
    case Console::GBA: return "GBA";
    case Console::SNES: return "SNES";
    case Console::NES: return "NES";
    case Console::N64: return "N64";
    case Console::MegaDrive: return "MegaDrive";
    case Console::NDS: return "NDS";
    case Console::ISO9660: return "ISO9660";
    case Console::XISO: return "XISO";
    }
    return "Unknown";
}

std::string console_name(Console console) {
    switch (console) {
    case Console::Unknown: return "Unknown";
    case Console::PS1: return "PlayStation (PS1)";
    case Console::PS2: return "PlayStation 2 (PS2)";
    case Console::PSP: return "PlayStation Portable (PSP)";
    case Console::PS3: return "PlayStation 3 (PS3)";
    case Console::Xbox: return "Microsoft Xbox";
    case Console::Xbox360: return "Microsoft Xbox 360";
    case Console::GameCube: return "Nintendo GameCube";
    case Console::Wii: return "Nintendo Wii";
    case Console::WiiU: return "Nintendo Wii U";
    case Console::Nintendo3DS: return "Nintendo 3DS";
    case Console::Dreamcast: return "Sega Dreamcast";
    case Console::Saturn: return "Sega Saturn";
    case Console::GameBoy: return "Nintendo Game Boy / Game Boy Color";
    case Console::GBA: return "Nintendo Game Boy Advance (GBA)";
    case Console::SNES: return "Super Nintendo Entertainment System (SNES)";
    case Console::NES: return "Nintendo Entertainment System (NES)";
    case Console::N64: return "Nintendo 64 (N64)";
    case Console::MegaDrive: return "Sega Mega Drive / Genesis";
    case Console::NDS: return "Nintendo DS (NDS)";
    case Console::ISO9660: return "ISO9660 disc image";
    case Console::XISO: return "Xbox XDVDFS (XISO) image";
    }
    return "Unknown";
}

std::string kind_name(ContainerKind kind) {
    switch (kind) {
    case ContainerKind::Unknown: return "unknown";
    case ContainerKind::DiscFolder: return "disc-folder";
    case ContainerKind::CartridgeFolder: return "cartridge-folder";
    case ContainerKind::DiscImage: return "disc-image";
    case ContainerKind::CartridgeImage: return "cartridge-image";
    }
    return "unknown";
}

std::string format_for_console(Console console) {
    switch (console) {
    case Console::PS1: return "ps1";
    case Console::PS2: return "ps2";
    case Console::PSP: return "psp";
    case Console::PS3: return "ps3";
    case Console::Xbox: return "xbox";
    case Console::Xbox360: return "xbox360";
    case Console::GameCube: return "gamecube";
    case Console::Wii: return "wii";
    case Console::WiiU: return "wiiu";
    case Console::Nintendo3DS: return "3ds";
    case Console::Dreamcast: return "dreamcast";
    case Console::Saturn: return "saturn";
    case Console::GameBoy: return "gb";
    case Console::GBA: return "gba";
    case Console::SNES: return "snes";
    case Console::NES: return "nes";
    case Console::N64: return "n64";
    case Console::MegaDrive: return "megadrive";
    case Console::NDS: return "nds";
    case Console::ISO9660: return "iso9660";
    case Console::XISO: return "xiso";
    case Console::Unknown: return "unknown";
    }
    return "unknown";
}

DetectionResult detect_path(const fs::path& path) {
    std::error_code error;
    if (!fs::exists(path, error)) throw Error("Path does not exist: " + path.string());
    if (fs::is_directory(path, error)) return detect_folder(path);
    if (fs::is_regular_file(path, error)) return detect_file(path);
    throw Error("Path is neither a file nor a directory: " + path.string());
}

Json detection_to_json(const DetectionResult& result) {
    Json json = Json::object();
    json.set("path", result.path);
    json.set("console", console_code(result.console));
    json.set("console_name", console_name(result.console));
    json.set("kind", kind_name(result.kind));
    json.set("format", result.format);
    json.set("confidence", static_cast<std::int64_t>(result.confidence));
    Json evidence = Json::array();
    for (const std::string& item : result.evidence) evidence.push(item);
    json.set("evidence", std::move(evidence));
    return json;
}

} // namespace repacker
