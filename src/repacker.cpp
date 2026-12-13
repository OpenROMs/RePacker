#include "repacker/repacker.h"

#include "repacker/cartridge/nds.h"
#include "repacker/cartridge/nes.h"
#include "repacker/cartridge/n64.h"
#include "repacker/cartridge/megadrive.h"
#include "repacker/disc/iso9660.h"
#include "repacker/disc/xiso.h"
#include "repacker/error.h"
#include "repacker/path_utils.h"
#include "repacker/version.h"

#include <algorithm>

namespace repacker {
namespace {

std::vector<std::string> collect_files(const fs::path& root) {
    std::vector<std::string> files;
    if (!fs::is_directory(root)) return files;
    std::error_code error;
    for (fs::recursive_directory_iterator it(root, error), end; it != end; it.increment(error)) {
        if (error) throw Error("Cannot walk output directory: " + error.message());
        if (!it->is_regular_file()) continue;
        files.push_back(fs::relative(it->path(), root).generic_string());
    }
    std::sort(files.begin(), files.end());
    return files;
}

bool is_cartridge_console(Console console) {
    return console == Console::NDS || console == Console::NES || console == Console::N64 ||
           console == Console::MegaDrive;
}

std::uint64_t total_bytes(const fs::path& root, const std::vector<std::string>& files) {
    std::uint64_t total = 0;
    for (const std::string& file : files) total += repacker::file_size(root / from_generic_string(file));
    return total;
}

void prepare_output_directory(const fs::path& output, bool force) {
    std::error_code error;
    if (fs::exists(output, error)) {
        if (!fs::is_directory(output, error)) {
            throw Error("Output path exists and is not a directory: " + output.string());
        }
        if (!directory_is_empty(output)) {
            if (!force) {
                throw Error("Output directory is not empty (use --force to replace): " +
                            output.string());
            }
            remove_directory_tree(output);
        }
    }
    ensure_directory(output);
}

void prepare_output_file(const fs::path& output, bool force) {
    std::error_code error;
    if (fs::exists(output, error) && !force) {
        throw Error("Output file already exists (use --force to replace): " + output.string());
    }
    if (output.has_parent_path()) ensure_directory(output.parent_path());
}

void update_repacker_json(const fs::path& output, const DetectionResult& detection,
                          const std::string& source, ContainerKind folder_kind) {
    Json metadata = Json::object();
    const fs::path path = output / "repacker.json";
    if (fs::exists(path)) {
        try {
            metadata = Json::parse(read_text_file(path));
        } catch (const Error&) {
            metadata = Json::object();
        }
    }
    if (metadata.get_string("format").empty()) metadata.set("format", detection.format);
    metadata.set("console", console_code(detection.console));
    metadata.set("kind", kind_name(folder_kind));
    metadata.set("tool", kToolName);
    metadata.set("version", kVersion);
    metadata.set("source", source);
    write_text_file(path, metadata.dump(2) + "\n");
}

} // namespace

Json OperationResult::to_json() const {
    Json json = Json::object();
    json.set("command", command);
    json.set("input", input);
    json.set("output", output);
    json.set("console", console_code(detection.console));
    json.set("console_name", console_name(detection.console));
    json.set("kind", kind_name(detection.kind));
    json.set("format", detection.format);
    json.set("confidence", static_cast<std::int64_t>(detection.confidence));
    json.set("bytes", bytes);
    json.set("progress", static_cast<std::int64_t>(progress));
    Json list = Json::array();
    for (const std::string& file : files) list.push(file);
    json.set("files", std::move(list));
    return json;
}

OperationResult unpack_path(const fs::path& input, const fs::path& output,
                            const OperationOptions& options) {
    OperationResult result;
    result.command = "unpack";
    result.input = to_generic_string(input);
    result.output = to_generic_string(output);
    result.detection = detect_path(input);

    if (result.detection.kind == ContainerKind::DiscFolder ||
        result.detection.kind == ContainerKind::CartridgeFolder) {
        throw Error("Input is already an unpacked folder; use 'repacker pack' to rebuild it");
    }
    if (result.detection.kind == ContainerKind::Unknown) {
        throw Error("Cannot unpack unsupported input: " + input.string());
    }

    prepare_output_directory(output, options.force);
    if (options.log) options.log->detail("Detected " + console_name(result.detection.console));

    switch (result.detection.console) {
    case Console::NDS: unpack_nds(input, output, options.progress); break;
    case Console::NES: unpack_nes(input, output, options.progress); break;
    case Console::N64: unpack_n64(input, output, options.progress); break;
    case Console::MegaDrive: unpack_megadrive(input, output, options.progress); break;
    case Console::PS1:
    case Console::PS2:
    case Console::PSP:
    case Console::PS3:
    case Console::ISO9660:
    case Console::XISO:
    case Console::Xbox:
        if (result.detection.format == "xiso") {
            unpack_xiso(input, output, options.progress);
        } else {
            unpack_iso9660(input, output, options.progress);
        }
        break;
    default:
        throw Error("No unpacker is available for " + console_name(result.detection.console));
    }

    update_repacker_json(output, result.detection, input.filename().string(),
                         is_cartridge_console(result.detection.console)
                             ? ContainerKind::CartridgeFolder
                             : ContainerKind::DiscFolder);

    result.files = collect_files(output);
    result.bytes = total_bytes(output, result.files);
    result.progress = 100;
    if (options.progress) options.progress->finish();
    return result;
}

OperationResult pack_path(const fs::path& input, const fs::path& output,
                          const OperationOptions& options) {
    OperationResult result;
    result.command = "pack";
    result.input = to_generic_string(input);
    result.output = to_generic_string(output);
    result.detection = detect_path(input);

    if (result.detection.kind != ContainerKind::DiscFolder &&
        result.detection.kind != ContainerKind::CartridgeFolder) {
        throw Error("pack expects an unpacked folder, got: " + input.string());
    }
    prepare_output_file(output, options.force);
    if (options.log) options.log->detail("Packing " + console_name(result.detection.console));

    switch (result.detection.console) {
    case Console::NDS:
        pack_nds(input, output, options.progress);
        break;
    case Console::NES:
        pack_nes(input, output, options.progress);
        break;
    case Console::N64:
        pack_n64(input, output, options.byte_order, options.progress);
        break;
    case Console::MegaDrive:
        pack_megadrive(input, output, options.progress);
        break;
    case Console::PS1:
    case Console::PS2:
    case Console::PSP:
    case Console::ISO9660:
        pack_iso9660(input, output, options.progress);
        break;
    case Console::Xbox:
    case Console::XISO:
        pack_xiso(input, output, options.progress);
        break;
    case Console::PS3:
        throw DelegationError(
            "pstools",
            "PS3 folders contain encrypted SELF/EDAT content; rebuild the image with pstools "
            "(make_ps3iso), then use 'repacker unpack' / 'repacker pack' for the ISO9660 layer.");
    case Console::WiiU:
        throw DelegationError(
            "wudtool",
            "Wii U Loadiine folders need wudtool/JWUDTool plus the disc key to rebuild a WUD/WUX "
            "image; RePacker does not ship or guess keys.");
    case Console::Nintendo3DS:
        throw DelegationError(
            "d3dse",
            "Nintendo 3DS exefs/romfs trees must be rebuilt with d3dse (or makerom) into a "
            "CCI/CIA; RePacker does not handle 3DS crypto.");
    case Console::GameCube:
    case Console::Wii:
        throw DelegationError(
            "wit",
            "GameCube/Wii disc folders use a proprietary filesystem; rebuild them with wit "
            "(Wiimms ISO Tools), then use 'repacker unpack' for ISO9660 images.");
    case Console::Dreamcast:
    case Console::Saturn:
        throw DelegationError(
            "gditools",
            "Dreamcast GD-ROM and Saturn disc folders require gditools/mkisofs; RePacker only "
            "rebuilds plain ISO9660 and XDVDFS images.");
    default:
        throw Error("No packer is available for " + console_name(result.detection.console));
    }

    result.files = {to_generic_string(output)};
    result.bytes = repacker::file_size(output);
    result.progress = 100;
    if (options.progress) options.progress->finish();
    return result;
}

} // namespace repacker
