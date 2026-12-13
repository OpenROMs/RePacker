#pragma once

#include "repacker/json.h"

#include <filesystem>
#include <string>
#include <vector>

namespace repacker {

enum class Console {
    Unknown,
    PS1,
    PS2,
    PSP,
    PS3,
    Xbox,
    Xbox360,
    GameCube,
    Wii,
    WiiU,
    Nintendo3DS,
    Dreamcast,
    Saturn,
    GameBoy,
    GBA,
    SNES,
    NES,
    N64,
    MegaDrive,
    NDS,
    ISO9660,
    XISO
};

enum class ContainerKind {
    Unknown,
    DiscFolder,
    CartridgeFolder,
    DiscImage,
    CartridgeImage
};

struct DetectionResult {
    Console console = Console::Unknown;
    ContainerKind kind = ContainerKind::Unknown;
    std::string format = "unknown";
    std::string path;
    int confidence = 0;
    std::vector<std::string> evidence;
};

std::string console_code(Console console);
std::string console_name(Console console);
std::string kind_name(ContainerKind kind);
std::string format_for_console(Console console);

DetectionResult detect_path(const std::filesystem::path& path);
Json detection_to_json(const DetectionResult& result);

} // namespace repacker
