#include "repacker/disc/mode2.h"

#include "repacker/disc/edcecc.h"
#include "repacker/disc/iso9660.h"
#include "repacker/error.h"
#include "repacker/json.h"
#include "repacker/path_utils.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace repacker {
namespace {

constexpr std::uint32_t kRawSector = 2352;
constexpr std::uint32_t kUserData = 2048;
constexpr std::uint32_t kUserOffset = 24;
constexpr std::uint32_t kMetadataStride = 32;

const std::uint8_t kSync[12] = {0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00};

std::uint8_t to_bcd(std::uint32_t value) {
    return static_cast<std::uint8_t>(((value / 10) << 4) | (value % 10));
}

void default_sector_header(std::uint8_t* sector, std::uint32_t lba) {
    for (int i = 0; i < 12; ++i) sector[i] = kSync[i];
    const std::uint32_t absolute = lba + 150;
    sector[12] = to_bcd(absolute / (60 * 75));
    sector[13] = to_bcd((absolute / 75) % 60);
    sector[14] = to_bcd(absolute % 75);
    sector[15] = 0x02;
    const std::uint8_t subheader[8] = {0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08, 0x00};
    for (int i = 0; i < 8; ++i) sector[16 + i] = subheader[i];
}

std::string first_cue_file(const std::string& text) {
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        const std::string trimmed = trim(line);
        const std::string upper = uppercase(trimmed);
        if (upper.rfind("FILE", 0) != 0) continue;
        std::string rest = trim(trimmed.substr(4));
        if (rest.empty()) continue;
        if (rest.front() == '"') {
            const std::size_t end = rest.find('"', 1);
            if (end != std::string::npos) return rest.substr(1, end - 1);
        }
        const std::size_t space = rest.find_first_of(" \t");
        return space == std::string::npos ? rest : rest.substr(0, space);
    }
    throw Error("CUE sheet has no FILE entry");
}

} // namespace

bool is_mode2_2352(const ByteBuffer& image) {
    if (image.size() < kRawSector) return false;
    for (int i = 0; i < 12; ++i) {
        if (image.at(static_cast<std::size_t>(i)) != kSync[i]) return false;
    }
    return image.at(15) == 0x02;
}

bool is_mode2_cue(const fs::path& cue) {
    try {
        const std::string text = read_text_file(cue);
        return uppercase(text).find("MODE2/2352") != std::string::npos &&
               uppercase(text).find("FILE") != std::string::npos;
    } catch (const Error&) {
        return false;
    }
}

fs::path mode2_cue_bin_path(const fs::path& cue) {
    const std::string name = first_cue_file(read_text_file(cue));
    return cue.parent_path() / fs::path(name);
}

void unpack_mode2(const fs::path& image_path, const fs::path& output_dir, Progress* progress) {
    const fs::path bin_path = is_mode2_cue(image_path) ? mode2_cue_bin_path(image_path) : image_path;
    const ByteBuffer raw = ByteBuffer::read_file(bin_path);
    if (!is_mode2_2352(raw) || raw.size() % kRawSector != 0) {
        throw Error("Input is not a raw Mode2/2352 BIN image");
    }

    const std::uint32_t count = static_cast<std::uint32_t>(raw.size() / kRawSector);
    ByteBuffer iso = ByteBuffer::zeros(static_cast<std::size_t>(count) * kUserData);
    ByteBuffer metadata = ByteBuffer::zeros(static_cast<std::size_t>(count) * kMetadataStride);
    ByteBuffer form2;
    std::uint32_t form2_count = 0;

    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint8_t* sector = raw.data() + static_cast<std::size_t>(i) * kRawSector;
        if (sector[15] != 0x02) throw Error("Sector is not Mode 2 at LBA " + std::to_string(i));
        const bool is_form2 = (sector[18] & 0x20) != 0;
        for (std::uint32_t j = 0; j < 24; ++j) {
            metadata.set(static_cast<std::size_t>(i) * kMetadataStride + j, sector[j]);
        }
        metadata.set(static_cast<std::size_t>(i) * kMetadataStride + 24, is_form2 ? 2 : 1);
        for (std::uint32_t j = 0; j < kUserData; ++j) {
            iso.set(static_cast<std::size_t>(i) * kUserData + j, sector[kUserOffset + j]);
        }
        if (is_form2) {
            form2.append(sector, kRawSector);
            ++form2_count;
        }
    }

    ensure_directory(output_dir);
    metadata.write_file(output_dir / "sectors.bin");
    form2.write_file(output_dir / "raw_form2.bin");

    Json json = Json::object();
    json.set("format", "mode2");
    json.set("sector_size", static_cast<std::uint64_t>(kRawSector));
    json.set("user_data_offset", static_cast<std::uint64_t>(kUserOffset));
    json.set("user_data_size", static_cast<std::uint64_t>(kUserData));
    json.set("sector_count", static_cast<std::uint64_t>(count));
    json.set("form2_count", static_cast<std::uint64_t>(form2_count));
    json.set("source", bin_path.filename().string());
    write_text_file(output_dir / "mode2.json", json.dump(2) + "\n");
    if (progress) {
        progress->set_total(3);
        progress->advance();
    }

    const fs::path temp_iso = output_dir / ".mode2-extract.iso";
    iso.write_file(temp_iso);
    try {
        unpack_iso9660(temp_iso, output_dir, nullptr);
    } catch (...) {
        fs::remove(temp_iso);
        throw;
    }
    fs::remove(temp_iso);
    if (progress) {
        progress->advance();
        progress->advance();
        progress->finish();
    }
}

void pack_mode2(const fs::path& directory, const fs::path& output, Progress* progress) {
    fs::path bin_path = output;
    if (lowercase(bin_path.extension().string()) == ".cue") bin_path.replace_extension(".bin");
    fs::path cue_path = bin_path;
    cue_path.replace_extension(".cue");

    const fs::path parent = bin_path.has_parent_path() ? bin_path.parent_path() : fs::path(".");
    ensure_directory(parent);
    const fs::path temp_iso = parent / (bin_path.stem().string() + ".mode2-build.iso");
    fs::remove(temp_iso);
    pack_iso9660(directory, temp_iso, nullptr);
    const ByteBuffer iso = ByteBuffer::read_file(temp_iso);
    fs::remove(temp_iso);
    if (iso.size() % kUserData != 0) throw Error("Rebuilt ISO is not 2048-byte sector aligned");
    const std::uint32_t iso_sectors = static_cast<std::uint32_t>(iso.size() / kUserData);

    ByteBuffer metadata;
    if (fs::exists(directory / "sectors.bin")) {
        metadata = ByteBuffer::read_file(directory / "sectors.bin");
        if (metadata.size() % kMetadataStride != 0) {
            throw Error("sectors.bin has an invalid size");
        }
    }
    const std::uint32_t metadata_count =
        static_cast<std::uint32_t>(metadata.size() / kMetadataStride);
    ByteBuffer form2;
    if (fs::exists(directory / "raw_form2.bin")) {
        form2 = ByteBuffer::read_file(directory / "raw_form2.bin");
    }
    std::size_t form2_cursor = 0;

    ByteBuffer raw = ByteBuffer::zeros(static_cast<std::size_t>(iso_sectors) * kRawSector);
    for (std::uint32_t i = 0; i < iso_sectors; ++i) {
        std::uint8_t* sector = raw.data() + static_cast<std::size_t>(i) * kRawSector;
        default_sector_header(sector, i);
        std::uint8_t form = 1;
        if (i < metadata_count) {
            for (std::uint32_t j = 0; j < 24; ++j) {
                sector[j] = metadata.at(static_cast<std::size_t>(i) * kMetadataStride + j);
            }
            form = metadata.at(static_cast<std::size_t>(i) * kMetadataStride + 24);
            if (form != 1 && form != 2) form = 1;
        }
        if (form == 2 && form2_cursor + kRawSector <= form2.size()) {
            std::copy(form2.data() + form2_cursor, form2.data() + form2_cursor + kRawSector,
                      sector);
            form2_cursor += kRawSector;
            compute_mode2_edcecc(sector);
            continue;
        }
        for (std::uint32_t j = 0; j < kUserData; ++j) {
            sector[kUserOffset + j] = iso.at(static_cast<std::size_t>(i) * kUserData + j);
        }
        compute_mode2_edcecc(sector);
    }

    raw.write_file(bin_path);
    std::ostringstream cue;
    cue << "FILE \"" << bin_path.filename().generic_string() << "\" BINARY\n";
    cue << "  TRACK 01 MODE2/2352\n";
    cue << "    INDEX 01 00:00:00\n";
    write_text_file(cue_path, cue.str());
    if (progress) {
        progress->set_total(1);
        progress->advance();
        progress->finish();
    }
}

} // namespace repacker
