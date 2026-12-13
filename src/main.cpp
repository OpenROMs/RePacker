#include "repacker/error.h"
#include "repacker/fingerprint.h"
#include "repacker/log.h"
#include "repacker/path_utils.h"
#include "repacker/repacker.h"
#include "repacker/version.h"

#include <iostream>
#include <string>
#include <vector>

namespace {

constexpr int kExitOk = 0;
constexpr int kExitUsage = 1;
constexpr int kExitUnsupported = 2;
constexpr int kExitDelegation = 3;
constexpr int kExitFailure = 4;

void print_usage(std::ostream& out) {
    out << "OpenROM RePacker " << repacker::kVersion << "\n"
        << "Usage:\n"
        << "  repacker [options] detect <path>\n"
        << "  repacker [options] unpack <input> <output-dir>\n"
        << "  repacker [options] pack <input-dir> <output>\n"
        << "  repacker --version | --help\n\n"
        << "Options:\n"
        << "  --json          Machine-readable JSON output\n"
        << "  --force, -f     Replace an existing output directory/file\n"
        << "  --verbose, -v   Extra diagnostics\n"
        << "  --quiet, -q     Suppress human-readable output\n"
        << "  --order <name>  N64 output byte order: z64, v64 or n64\n"
        << "  --help, -h      Show this help\n"
        << "  --version, -V   Show the version\n\n"
        << "Supported disc folders: PS1, PS2, PSP, PS3, Xbox, Xbox 360, GameCube,\n"
        << "  Wii, Wii U (Loadiine), 3DS ExeFS/RomFS, Dreamcast, Saturn.\n"
        << "Supported images: ISO9660 (.iso), Xbox XDVDFS (.iso/.xiso), GameCube (.iso/.gcm),\n"
        << "  PS1/PS2 Mode2/2352 (.bin/.cue), ExeFS (.exefs), RomFS (.romfs), NDS (.nds/.srl),\n"
        << "  NES (.nes), N64 (.z64/.n64/.v64), GB/GBC (.gb/.gbc), GBA (.gba),\n"
        << "  SNES (.sfc/.smc), Mega Drive/Genesis (.md/.gen/.bin).\n"
        << "Progress is written to stderr as 'Progress: XX%' unless --json/--quiet is used.\n";
}

struct ParsedArgs {
    std::string command;
    std::vector<std::string> positionals;
    bool json = false;
    bool force = false;
    bool verbose = false;
    bool quiet = false;
    bool help = false;
    bool version = false;
    std::string order;
};

ParsedArgs parse_args(int argc, char** argv) {
    ParsedArgs parsed;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--json") {
            parsed.json = true;
        } else if (arg == "--force" || arg == "-f") {
            parsed.force = true;
        } else if (arg == "--verbose" || arg == "-v") {
            parsed.verbose = true;
        } else if (arg == "--quiet" || arg == "-q") {
            parsed.quiet = true;
        } else if (arg == "--help" || arg == "-h") {
            parsed.help = true;
        } else if (arg == "--version" || arg == "-V") {
            parsed.version = true;
        } else if (arg == "--order") {
            if (i + 1 >= argc) throw repacker::UsageError("--order requires a value");
            parsed.order = argv[++i];
        } else if (!arg.empty() && arg.front() == '-') {
            throw repacker::UsageError("Unknown option: " + arg);
        } else if (parsed.command.empty() &&
                   (arg == "detect" || arg == "unpack" || arg == "pack" || arg == "version" ||
                    arg == "help")) {
            parsed.command = arg;
        } else {
            parsed.positionals.push_back(arg);
        }
    }
    return parsed;
}

void print_detection(const repacker::DetectionResult& result) {
    std::cout << "Path:       " << result.path << '\n'
              << "Console:    " << repacker::console_name(result.console) << '\n'
              << "Code:       " << repacker::console_code(result.console) << '\n'
              << "Kind:       " << repacker::kind_name(result.kind) << '\n'
              << "Format:     " << result.format << '\n'
              << "Confidence: " << result.confidence << "%\n";
    if (!result.evidence.empty()) {
        std::cout << "Evidence:\n";
        for (const std::string& item : result.evidence) std::cout << "  - " << item << '\n';
    }
}

void print_json(const repacker::Json& json) { std::cout << json.dump(2) << '\n'; }

int run(int argc, char** argv) {
    const ParsedArgs args = parse_args(argc, argv);
    if (args.help || args.command == "help") {
        print_usage(std::cout);
        return kExitOk;
    }
    if (args.version || args.command == "version") {
        std::cout << repacker::kToolName << ' ' << repacker::kVersion << '\n'
                  << repacker::kProjectUrl << '\n';
        return kExitOk;
    }
    if (args.command.empty()) {
        print_usage(std::cerr);
        return kExitUsage;
    }

    const bool quiet = args.quiet;
    repacker::Log log(std::cout, std::cerr, quiet, args.verbose);

    if (args.command == "detect") {
        if (args.positionals.size() != 1) {
            throw repacker::UsageError("detect expects exactly one path");
        }
        const repacker::DetectionResult result =
            repacker::detect_path(repacker::fs::path(args.positionals[0]));
        if (args.json) {
            print_json(repacker::detection_to_json(result));
        } else if (!quiet) {
            print_detection(result);
        }
        return result.console == repacker::Console::Unknown ? kExitUnsupported : kExitOk;
    }

    if (args.positionals.size() != 2) {
        throw repacker::UsageError(args.command + " expects an input and an output path");
    }

    repacker::Progress progress(std::cerr, !quiet && !args.json);
    repacker::OperationOptions options;
    options.force = args.force;
    options.json = args.json;
    options.byte_order = args.order;
    options.progress = &progress;
    options.log = &log;

    const repacker::fs::path input = args.positionals[0];
    const repacker::fs::path output = args.positionals[1];

    repacker::OperationResult result =
        args.command == "unpack" ? repacker::unpack_path(input, output, options)
                                 : repacker::pack_path(input, output, options);

    if (args.json) {
        print_json(result.to_json());
    } else if (!quiet) {
        if (args.command == "unpack") {
            std::cout << "Unpacked: " << result.input << '\n'
                      << "Output:   " << result.output << '\n';
        } else {
            std::cout << "Packed:   " << result.input << '\n'
                      << "Output:   " << result.output << '\n';
        }
        std::cout << "Console:  " << repacker::console_name(result.detection.console) << '\n'
                  << "Format:   " << result.detection.format << '\n'
                  << "Files:    " << result.files.size() << '\n'
                  << "Bytes:    " << result.bytes << '\n';
    }
    return kExitOk;
}

} // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const repacker::DelegationError& error) {
        repacker::Json json = repacker::Json::object();
        json.set("error", error.what());
        json.set("delegation", true);
        json.set("tool", error.tool());
        bool wants_json = false;
        for (int i = 1; i < argc; ++i) {
            if (std::string(argv[i]) == "--json") wants_json = true;
        }
        if (wants_json) {
            print_json(json);
        } else {
            std::cerr << "error: " << error.what() << '\n'
                      << "required tool: " << error.tool() << '\n';
        }
        return kExitDelegation;
    } catch (const repacker::UsageError& error) {
        std::cerr << "error: " << error.what() << "\n\n";
        print_usage(std::cerr);
        return kExitUsage;
    } catch (const repacker::Error& error) {
        bool wants_json = false;
        for (int i = 1; i < argc; ++i) {
            if (std::string(argv[i]) == "--json") wants_json = true;
        }
        if (wants_json) {
            repacker::Json json = repacker::Json::object();
            json.set("error", error.what());
            print_json(json);
        } else {
            std::cerr << "error: " << error.what() << '\n';
        }
        return kExitFailure;
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return kExitFailure;
    }
}
