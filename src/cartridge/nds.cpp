#include "repacker/cartridge/nds.h"

#include "repacker/checksum.h"
#include "repacker/error.h"
#include "repacker/json.h"
#include "repacker/path_utils.h"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace repacker {
namespace {

constexpr std::uint32_t kHeaderSize = 0x200;
constexpr std::uint32_t kDefaultHeaderRegion = 0x4000;
constexpr std::uint32_t kOverlayEntrySize = 32;
constexpr std::uint32_t kBannerSize = 0x840;
constexpr std::uint32_t kDsiBannerSize = 0x23C0;
constexpr std::uint16_t kRootDirId = 0xF000;
constexpr std::uint16_t kDirIdMask = 0x0FFF;
constexpr std::uint32_t kMaxFiles = 61440;
constexpr std::uint32_t kMaxDirectories = 4096;

std::uint32_t align4(std::uint32_t value) { return (value + 3U) & ~3U; }

std::string trim_field(const ByteBuffer& image, std::size_t offset, std::size_t length) {
    std::string value;
    value.reserve(length);
    for (std::size_t i = 0; i < length; ++i) {
        const char c = static_cast<char>(image.at(offset + i));
        if (c == '\0') break;
        value.push_back(c);
    }
    while (!value.empty() && (value.back() == ' ' || value.back() == '\0')) value.pop_back();
    return value;
}

bool valid_nds_name(const std::string& name) {
    if (name.empty() || name.size() > 127) return false;
    if (name == "." || name == "..") return false;
    for (unsigned char c : name) {
        if (c < 0x20 || c > 0x7E) return false;
        if (c == '\\' || c == '/' || c == '?' || c == '"' || c == '<' || c == '>' || c == '*' ||
            c == ':' || c == ';' || c == '|') {
            return false;
        }
    }
    return true;
}

void append_u16le(ByteBuffer& buffer, std::uint16_t value) {
    buffer.append(static_cast<std::uint8_t>(value & 0xFF));
    buffer.append(static_cast<std::uint8_t>(value >> 8));
}

struct NdsNode {
    std::string name;
    bool directory = false;
    fs::path source;
    NdsNode* parent = nullptr;
    std::vector<std::unique_ptr<NdsNode>> children;
    std::uint16_t dir_index = 0;
    std::uint32_t entry_start = 0;
    std::uint16_t first_file_id = 0;
    std::uint32_t file_id = 0;
    std::uint32_t size = 0;
    std::uint32_t data_offset = 0;
};

void collect_tree(const fs::path& directory, NdsNode* node, int depth) {
    if (depth > 64) throw Error("NitroFS folder nesting is too deep");
    std::set<std::string> folded_names;
    for (const fs::path& entry : list_directory(directory)) {
        const std::string name = entry.filename().string();
        if (!valid_nds_name(name)) throw Error("Invalid NitroFS name: " + name);
        if (!folded_names.insert(lowercase(name)).second) {
            throw Error("NitroFS names collide case-insensitively: " + name);
        }
        std::error_code error;
        if (fs::is_directory(entry, error)) {
            auto child = std::make_unique<NdsNode>();
            child->name = name;
            child->directory = true;
            child->source = entry;
            child->parent = node;
            collect_tree(entry, child.get(), depth + 1);
            node->children.push_back(std::move(child));
        } else if (fs::is_regular_file(entry, error)) {
            auto child = std::make_unique<NdsNode>();
            child->name = name;
            child->directory = false;
            child->source = entry;
            child->parent = node;
            const std::uint64_t size = repacker::file_size(entry);
            if (size > 0xFFFFFFFFULL) throw Error("NitroFS file is too large: " + name);
            child->size = static_cast<std::uint32_t>(size);
            node->children.push_back(std::move(child));
        }
    }
    std::sort(node->children.begin(), node->children.end(),
              [](const std::unique_ptr<NdsNode>& a, const std::unique_ptr<NdsNode>& b) {
                  return a->name < b->name;
              });
}

std::unique_ptr<NdsNode> build_tree(const fs::path& directory, bool exists) {
    auto root = std::make_unique<NdsNode>();
    root->directory = true;
    root->source = directory;
    if (exists) collect_tree(directory, root.get(), 0);
    return root;
}

void assign_ids(NdsNode* root, std::vector<NdsNode*>& directories) {
    directories.clear();
    root->dir_index = 0;
    directories.push_back(root);
    for (std::size_t index = 0; index < directories.size(); ++index) {
        for (auto& child : directories[index]->children) {
            if (!child->directory) continue;
            if (directories.size() >= kMaxDirectories) {
                throw Error("NitroFS contains more than 4096 directories");
            }
            child->dir_index = static_cast<std::uint16_t>(directories.size());
            directories.push_back(child.get());
        }
    }

    std::uint32_t next_file = 0;
    for (NdsNode* directory : directories) {
        directory->first_file_id = static_cast<std::uint16_t>(next_file);
        for (auto& child : directory->children) {
            if (child->directory) continue;
            child->file_id = next_file++;
            if (next_file > kMaxFiles) throw Error("NitroFS contains more than 61440 files");
        }
    }
}

ByteBuffer build_fnt(const std::vector<NdsNode*>& directories) {
    ByteBuffer fnt = ByteBuffer::zeros(directories.size() * 8);
    for (std::size_t index = 0; index < directories.size(); ++index) {
        NdsNode* directory = directories[index];
        directory->entry_start = static_cast<std::uint32_t>(fnt.size());
        for (const auto& child : directory->children) {
            const auto length = static_cast<std::uint8_t>(child->name.size());
            fnt.append(static_cast<std::uint8_t>(child->directory ? (0x80U | length) : length));
            for (char c : child->name) fnt.append(static_cast<std::uint8_t>(c));
            if (child->directory) {
                append_u16le(fnt, static_cast<std::uint16_t>(kRootDirId | child->dir_index));
            }
        }
        fnt.append(static_cast<std::uint8_t>(0));
        fnt.write_u32le(index * 8, directory->entry_start);
        fnt.write_u16le(index * 8 + 4, directory->first_file_id);
        const std::uint16_t parent_id =
            directory->parent
                ? static_cast<std::uint16_t>(kRootDirId | directory->parent->dir_index)
                : kRootDirId;
        fnt.write_u16le(index * 8 + 6, parent_id);
    }
    while (fnt.size() % 4 != 0) fnt.append(static_cast<std::uint8_t>(0));
    return fnt;
}

std::map<std::uint16_t, std::string> parse_fnt(const ByteBuffer& fnt, std::uint32_t fat_count) {
    std::map<std::uint16_t, std::string> files;
    std::vector<bool> visited(kMaxDirectories, false);

    std::function<void(std::uint16_t, const std::string&, int)> walk =
        [&](std::uint16_t dir_index, const std::string& prefix, int depth) {
            if (depth > 64) throw Error("NitroFS directory nesting is too deep");
            if (dir_index >= kMaxDirectories) throw Error("NitroFS directory id is out of range");
            const std::size_t table = static_cast<std::size_t>(dir_index) * 8;
            if (table + 8 > fnt.size()) throw Error("NitroFS FNT directory table is truncated");
            const std::uint32_t entry_start = fnt.read_u32le(table);
            std::uint16_t file_id = fnt.read_u16le(table + 4);
            if (entry_start >= fnt.size()) throw Error("NitroFS FNT entry start is out of range");

            std::size_t position = entry_start;
            while (true) {
                if (position >= fnt.size()) throw Error("NitroFS FNT entry table is truncated");
                const std::uint8_t type = fnt.at(position++);
                if (type == 0) break;
                if (type == 0x80) throw Error("NitroFS FNT contains a reserved entry");
                const std::size_t length = type & 0x7F;
                if (length == 0 || position + length > fnt.size()) {
                    throw Error("NitroFS FNT entry name is truncated");
                }
                std::string name;
                name.reserve(length);
                for (std::size_t i = 0; i < length; ++i) {
                    name.push_back(static_cast<char>(fnt.at(position + i)));
                }
                position += length;
                if (!valid_nds_name(name)) {
                    throw Error("NitroFS FNT contains an unsafe name: " + name);
                }
                const std::string path = prefix.empty() ? name : prefix + "/" + name;
                if ((type & 0x80) != 0) {
                    if (position + 2 > fnt.size()) {
                        throw Error("NitroFS FNT subdirectory id is truncated");
                    }
                    const std::uint16_t child_id = fnt.read_u16le(position);
                    position += 2;
                    const std::uint16_t child_index =
                        static_cast<std::uint16_t>(child_id & kDirIdMask);
                    if (child_index >= kMaxDirectories) {
                        throw Error("NitroFS FNT subdirectory id is out of range");
                    }
                    if (!visited[child_index]) {
                        visited[child_index] = true;
                        walk(child_index, path, depth + 1);
                    }
                } else {
                    if (file_id >= fat_count) {
                        throw Error("NitroFS FNT references a file id outside the FAT");
                    }
                    if (!files.emplace(file_id, path).second) {
                        throw Error("NitroFS FNT assigns the same file id twice");
                    }
                    ++file_id;
                }
            }
        };

    visited[0] = true;
    walk(0, "", 0);
    return files;
}

struct FatEntry {
    std::uint32_t start = 0;
    std::uint32_t end = 0;
};

std::vector<FatEntry> parse_fat(const ByteBuffer& image, std::uint32_t offset, std::uint32_t size) {
    std::vector<FatEntry> entries;
    if (size == 0) return entries;
    if (size % 8 != 0) throw Error("NitroFS FAT size is not a multiple of 8");
    if (static_cast<std::uint64_t>(offset) + size > image.size()) {
        throw Error("NitroFS FAT lies outside the ROM");
    }
    const ByteBuffer fat = image.slice(offset, size);
    const std::size_t count = size / 8;
    entries.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        FatEntry entry;
        entry.start = fat.read_u32le(i * 8);
        entry.end = fat.read_u32le(i * 8 + 4);
        if (entry.start > entry.end || entry.end > image.size()) {
            throw Error("NitroFS FAT entry points outside the ROM");
        }
        entries.push_back(entry);
    }
    return entries;
}

struct OverlayEntry {
    std::uint32_t id = 0;
    std::uint32_t file_id = 0;
    std::uint32_t flags = 0;
    std::int64_t new_file_id = -1;
};

struct OverlayTable {
    ByteBuffer raw;
    std::vector<OverlayEntry> entries;
};

OverlayTable parse_overlay_table(const ByteBuffer& image, std::uint32_t offset, std::uint32_t size) {
    OverlayTable table;
    if (size == 0) return table;
    if (static_cast<std::uint64_t>(offset) + size > image.size()) {
        throw Error("NitroFS overlay table lies outside the ROM");
    }
    const std::uint32_t count = size / kOverlayEntrySize;
    if (count == 0) return table;
    table.raw = image.slice(offset, count * kOverlayEntrySize);
    table.entries.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        OverlayEntry entry;
        entry.id = table.raw.read_u32le(i * kOverlayEntrySize);
        entry.file_id = table.raw.read_u32le(i * kOverlayEntrySize + 24);
        entry.flags = table.raw.read_u32le(i * kOverlayEntrySize + 28);
        table.entries.push_back(entry);
    }
    return table;
}

Json entry_json(std::uint32_t offset, std::uint32_t size) {
    Json value = Json::object();
    value.set("offset", static_cast<std::uint64_t>(offset));
    value.set("size", static_cast<std::uint64_t>(size));
    return value;
}

std::string overlay_file_name(const std::string& folder, std::uint32_t id) {
    return folder + "/overlay_" + std::to_string(id) + ".bin";
}

} // namespace

bool is_nds_image(const ByteBuffer& image) {
    if (image.size() < kHeaderSize) return false;
    const std::uint32_t arm9_offset = image.read_u32le(0x20);
    const std::uint32_t arm9_size = image.read_u32le(0x2C);
    const std::uint32_t arm7_offset = image.read_u32le(0x30);
    const std::uint32_t arm7_size = image.read_u32le(0x3C);
    const std::uint32_t fnt_offset = image.read_u32le(0x40);
    const std::uint32_t fnt_size = image.read_u32le(0x44);
    const std::uint32_t fat_offset = image.read_u32le(0x48);
    const std::uint32_t fat_size = image.read_u32le(0x4C);
    const std::uint32_t total_size = image.read_u32le(0x80);
    if (arm9_size == 0 || arm9_offset < kHeaderSize) return false;
    if (static_cast<std::uint64_t>(arm9_offset) + arm9_size > image.size()) return false;
    if (arm7_size != 0 &&
        static_cast<std::uint64_t>(arm7_offset) + arm7_size > image.size()) {
        return false;
    }
    if (fnt_size != 0 && static_cast<std::uint64_t>(fnt_offset) + fnt_size > image.size()) {
        return false;
    }
    if (fat_size != 0 && static_cast<std::uint64_t>(fat_offset) + fat_size > image.size()) {
        return false;
    }
    if (fat_size % 8 != 0) return false;
    if (total_size != 0 && total_size > image.size()) return false;
    return true;
}

NdsHeader parse_nds_header(const ByteBuffer& image) {
    if (image.size() < kHeaderSize) throw Error("Nintendo DS image is smaller than 0x200 bytes");
    NdsHeader header;
    for (std::size_t i = 0; i < kHeaderSize; ++i) header.raw[i] = image.at(i);
    header.title = trim_field(image, 0x00, 12);
    header.game_code = trim_field(image, 0x0C, 4);
    header.maker_code = trim_field(image, 0x10, 2);
    header.unit_code = image.at(0x12);
    header.encryption_seed = image.at(0x13);
    header.device_capacity = image.at(0x14);
    header.rom_version = image.at(0x1E);
    header.autostart = image.at(0x1F);
    header.arm9_offset = image.read_u32le(0x20);
    header.arm9_entry = image.read_u32le(0x24);
    header.arm9_ram = image.read_u32le(0x28);
    header.arm9_size = image.read_u32le(0x2C);
    header.arm7_offset = image.read_u32le(0x30);
    header.arm7_entry = image.read_u32le(0x34);
    header.arm7_ram = image.read_u32le(0x38);
    header.arm7_size = image.read_u32le(0x3C);
    header.fnt_offset = image.read_u32le(0x40);
    header.fnt_size = image.read_u32le(0x44);
    header.fat_offset = image.read_u32le(0x48);
    header.fat_size = image.read_u32le(0x4C);
    header.arm9_overlay_offset = image.read_u32le(0x50);
    header.arm9_overlay_size = image.read_u32le(0x54);
    header.arm7_overlay_offset = image.read_u32le(0x58);
    header.arm7_overlay_size = image.read_u32le(0x5C);
    header.banner_offset = image.read_u32le(0x68);
    header.secure_area_crc = image.read_u16le(0x6C);
    header.total_used_rom_size = image.read_u32le(0x80);
    header.rom_header_size = image.read_u32le(0x84);
    header.logo_crc = image.read_u16le(0x15C);
    header.header_crc = image.read_u16le(0x15E);
    return header;
}

std::uint16_t nds_header_crc(const ByteBuffer& header) {
    if (header.size() < 0x15E) throw Error("NDS header is too small to checksum");
    return crc16_nds(header.data(), 0x15E);
}

std::uint16_t nds_logo_crc(const ByteBuffer& header) {
    if (header.size() < 0x15C) throw Error("NDS header is too small to checksum the logo");
    return crc16_nds(header.data() + 0xC0, 156);
}

void unpack_nds(const fs::path& image_path, const fs::path& output_dir, Progress* progress) {
    const ByteBuffer image = ByteBuffer::read_file(image_path);
    if (!is_nds_image(image)) throw Error("Not a Nintendo DS ROM (inconsistent header offsets)");
    const NdsHeader header = parse_nds_header(image);
    ensure_directory(output_dir);

    const std::uint32_t header_region =
        std::min<std::uint32_t>(std::max(header.arm9_offset, kHeaderSize),
                                static_cast<std::uint32_t>(image.size()));
    if (static_cast<std::uint64_t>(header.arm9_offset) + header.arm9_size > image.size()) {
        throw Error("ARM9 region lies outside the ROM");
    }
    if (header.arm7_size != 0 &&
        static_cast<std::uint64_t>(header.arm7_offset) + header.arm7_size > image.size()) {
        throw Error("ARM7 region lies outside the ROM");
    }

    if (progress) progress->set_total(8);
    image.slice(0, header_region).write_file(output_dir / "header.bin");
    if (progress) progress->advance();

    const ByteBuffer arm9 = image.slice(header.arm9_offset, header.arm9_size);
    arm9.write_file(output_dir / "arm9.bin");
    if (progress) progress->advance();

    const ByteBuffer arm7 = header.arm7_size != 0
                                ? image.slice(header.arm7_offset, header.arm7_size)
                                : ByteBuffer::zeros(0);
    arm7.write_file(output_dir / "arm7.bin");
    if (progress) progress->advance();

    std::uint32_t banner_size = 0;
    if (header.banner_offset != 0 && header.banner_offset < image.size()) {
        banner_size = (header.unit_code & 0x02U) != 0 ? kDsiBannerSize : kBannerSize;
        banner_size = std::min<std::uint32_t>(
            banner_size, static_cast<std::uint32_t>(image.size()) - header.banner_offset);
        if (banner_size >= 0x20) {
            image.slice(header.banner_offset, banner_size).write_file(output_dir / "banner.bin");
        } else {
            banner_size = 0;
        }
    }
    if (progress) progress->advance();

    const std::vector<FatEntry> fat = parse_fat(image, header.fat_offset, header.fat_size);
    const std::map<std::uint16_t, std::string> named =
        header.fnt_size != 0 ? parse_fnt(image.slice(header.fnt_offset, header.fnt_size),
                                         static_cast<std::uint32_t>(fat.size()))
                             : std::map<std::uint16_t, std::string>{};

    OverlayTable arm9_overlays =
        parse_overlay_table(image, header.arm9_overlay_offset, header.arm9_overlay_size);
    OverlayTable arm7_overlays =
        parse_overlay_table(image, header.arm7_overlay_offset, header.arm7_overlay_size);

    std::set<std::uint32_t> referenced;
    const auto extract_fat = [&](std::uint32_t file_id) -> ByteBuffer {
        const FatEntry& entry = fat.at(file_id);
        return image.slice(entry.start, entry.end - entry.start);
    };

    if (!arm9_overlays.entries.empty()) {
        ensure_directory(output_dir / "arm9_overlays");
        arm9_overlays.raw.write_file(output_dir / "arm9_overlay_table.bin");
        for (const OverlayEntry& entry : arm9_overlays.entries) {
            if (entry.file_id >= fat.size()) continue;
            extract_fat(entry.file_id)
                .write_file(output_dir / "arm9_overlays" /
                            ("overlay_" + std::to_string(entry.id) + ".bin"));
            referenced.insert(entry.file_id);
        }
    }
    if (!arm7_overlays.entries.empty()) {
        ensure_directory(output_dir / "arm7_overlays");
        arm7_overlays.raw.write_file(output_dir / "arm7_overlay_table.bin");
        for (const OverlayEntry& entry : arm7_overlays.entries) {
            if (entry.file_id >= fat.size()) continue;
            extract_fat(entry.file_id)
                .write_file(output_dir / "arm7_overlays" /
                            ("overlay_" + std::to_string(entry.id) + ".bin"));
            referenced.insert(entry.file_id);
        }
    }
    if (progress) progress->advance();

    ensure_directory(output_dir / "data");
    for (const auto& item : named) {
        const ByteBuffer data = extract_fat(item.first);
        const fs::path target = safe_join(output_dir / "data", item.second);
        ensure_directory(target.parent_path());
        data.write_file(target);
        referenced.insert(item.first);
    }
    if (progress) progress->advance();

    std::uint32_t orphan_count = 0;
    for (std::uint32_t file_id = 0; file_id < fat.size(); ++file_id) {
        if (referenced.count(file_id) != 0) continue;
        ensure_directory(output_dir / "fat");
        extract_fat(file_id)
            .write_file(output_dir / "fat" /
                        ("file_" + std::to_string(file_id) + ".bin"));
        ++orphan_count;
    }
    if (progress) progress->advance();

    Json metadata = Json::object();
    metadata.set("format", "nds");
    metadata.set("console", "nds");
    metadata.set("title", header.title);
    metadata.set("game_code", header.game_code);
    metadata.set("maker_code", header.maker_code);
    metadata.set("unit_code", static_cast<std::uint64_t>(header.unit_code));
    metadata.set("encryption_seed", static_cast<std::uint64_t>(header.encryption_seed));
    metadata.set("device_capacity", static_cast<std::uint64_t>(header.device_capacity));
    metadata.set("rom_version", static_cast<std::uint64_t>(header.rom_version));
    metadata.set("autostart", static_cast<std::uint64_t>(header.autostart));
    metadata.set("arm9", entry_json(header.arm9_offset, header.arm9_size));
    metadata.set("arm7", entry_json(header.arm7_offset, header.arm7_size));
    metadata.set("fnt", entry_json(header.fnt_offset, header.fnt_size));
    metadata.set("fat", entry_json(header.fat_offset, header.fat_size));
    metadata.set("arm9_overlays",
                 entry_json(header.arm9_overlay_offset, header.arm9_overlay_size));
    metadata.set("arm7_overlays",
                 entry_json(header.arm7_overlay_offset, header.arm7_overlay_size));
    metadata.set("banner", entry_json(header.banner_offset, banner_size));
    metadata.set("secure_area_crc", static_cast<std::uint64_t>(header.secure_area_crc));
    metadata.set("total_used_rom_size",
                 static_cast<std::uint64_t>(header.total_used_rom_size));
    metadata.set("rom_header_size", static_cast<std::uint64_t>(header.rom_header_size));
    metadata.set("logo_crc", static_cast<std::uint64_t>(header.logo_crc));
    metadata.set("header_crc", static_cast<std::uint64_t>(header.header_crc));
    metadata.set("source_size", static_cast<std::uint64_t>(image.size()));
    metadata.set("header_region_size", static_cast<std::uint64_t>(header_region));
    metadata.set("fat_entries", static_cast<std::uint64_t>(fat.size()));
    metadata.set("nitrofs_files", static_cast<std::uint64_t>(named.size()));
    metadata.set("orphan_files", static_cast<std::uint64_t>(orphan_count));
    metadata.set("arm9_overlay_count",
                 static_cast<std::uint64_t>(arm9_overlays.entries.size()));
    metadata.set("arm7_overlay_count",
                 static_cast<std::uint64_t>(arm7_overlays.entries.size()));
    write_text_file(output_dir / "header.json", metadata.dump(2) + "\n");
    if (progress) {
        progress->advance();
        progress->finish();
    }
}

void pack_nds(const fs::path& directory, const fs::path& output, Progress* progress) {
    if (!fs::exists(directory / "header.json")) {
        throw Error("NDS pack input is missing header.json");
    }
    if (!fs::exists(directory / "header.bin")) {
        throw Error("NDS pack input is missing header.bin");
    }
    if (!fs::exists(directory / "arm9.bin")) {
        throw Error("NDS pack input is missing arm9.bin");
    }
    if (!fs::exists(directory / "arm7.bin")) {
        throw Error("NDS pack input is missing arm7.bin");
    }

    const Json metadata = Json::parse(read_text_file(directory / "header.json"));
    if (metadata.contains("format") && metadata.get_string("format") != "nds") {
        throw Error("header.json does not describe a Nintendo DS ROM");
    }
    ByteBuffer header = ByteBuffer::read_file(directory / "header.bin");
    const ByteBuffer arm9 = ByteBuffer::read_file(directory / "arm9.bin");
    const ByteBuffer arm7 = ByteBuffer::read_file(directory / "arm7.bin");
    const ByteBuffer banner = fs::exists(directory / "banner.bin")
                                  ? ByteBuffer::read_file(directory / "banner.bin")
                                  : ByteBuffer::zeros(0);
    if (header.size() < kHeaderSize) throw Error("header.bin must be at least 0x200 bytes");

    const fs::path data_dir = directory / "data";
    auto root = build_tree(data_dir, fs::is_directory(data_dir));
    std::vector<NdsNode*> directories;
    assign_ids(root.get(), directories);
    const ByteBuffer fnt = build_fnt(directories);

    struct FileEntry {
        fs::path source;
        std::uint32_t size = 0;
        std::uint32_t file_id = 0;
        std::uint32_t data_offset = 0;
    };
    std::vector<FileEntry> files;
    std::uint32_t next_file_id = 0;
    for (NdsNode* node : directories) {
        for (const auto& child : node->children) {
            if (child->directory) continue;
            FileEntry entry;
            entry.source = child->source;
            entry.size = child->size;
            entry.file_id = next_file_id++;
            files.push_back(entry);
        }
    }

    OverlayTable arm9_overlays;
    OverlayTable arm7_overlays;
    const auto load_overlay_table = [&](const std::string& name, OverlayTable& table) {
        if (!fs::exists(directory / name)) return;
        const ByteBuffer raw = ByteBuffer::read_file(directory / name);
        if (raw.size() % kOverlayEntrySize != 0) {
            throw Error(name + " is not a multiple of 32 bytes");
        }
        table.raw = raw;
        for (std::size_t i = 0; i < raw.size() / kOverlayEntrySize; ++i) {
            OverlayEntry entry;
            entry.id = raw.read_u32le(i * kOverlayEntrySize);
            entry.file_id = raw.read_u32le(i * kOverlayEntrySize + 24);
            entry.flags = raw.read_u32le(i * kOverlayEntrySize + 28);
            table.entries.push_back(entry);
        }
    };
    load_overlay_table("arm9_overlay_table.bin", arm9_overlays);
    load_overlay_table("arm7_overlay_table.bin", arm7_overlays);

    const auto add_overlays = [&](OverlayTable& table, const std::string& folder) {
        for (OverlayEntry& entry : table.entries) {
            const fs::path path = directory / overlay_file_name(folder, entry.id);
            if (!fs::exists(path)) continue;
            FileEntry file;
            file.source = path;
            file.size = static_cast<std::uint32_t>(repacker::file_size(path));
            file.file_id = next_file_id++;
            entry.new_file_id = file.file_id;
            files.push_back(file);
        }
    };
    add_overlays(arm9_overlays, "arm9_overlays");
    add_overlays(arm7_overlays, "arm7_overlays");

    if (fs::is_directory(directory / "fat")) {
        std::vector<std::pair<std::uint32_t, fs::path>> orphans;
        for (const fs::path& entry : list_directory(directory / "fat")) {
            const std::string name = entry.filename().string();
            if (!fs::is_regular_file(entry)) continue;
            if (name.rfind("file_", 0) != 0 || name.size() <= 9) continue;
            const std::string number = name.substr(5, name.size() - 9);
            try {
                orphans.emplace_back(static_cast<std::uint32_t>(std::stoul(number)), entry);
            } catch (const std::exception&) {
                continue;
            }
        }
        std::sort(orphans.begin(), orphans.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& orphan : orphans) {
            FileEntry file;
            file.source = orphan.second;
            file.size = static_cast<std::uint32_t>(repacker::file_size(orphan.second));
            file.file_id = next_file_id++;
            files.push_back(file);
        }
    }
    if (next_file_id > kMaxFiles) throw Error("NDS ROM would contain more than 61440 files");

    for (std::size_t i = 0; i < arm9_overlays.entries.size(); ++i) {
        if (arm9_overlays.entries[i].new_file_id >= 0) {
            arm9_overlays.raw.write_u32le(
                i * kOverlayEntrySize + 24,
                static_cast<std::uint32_t>(arm9_overlays.entries[i].new_file_id));
        }
    }
    for (std::size_t i = 0; i < arm7_overlays.entries.size(); ++i) {
        if (arm7_overlays.entries[i].new_file_id >= 0) {
            arm7_overlays.raw.write_u32le(
                i * kOverlayEntrySize + 24,
                static_cast<std::uint32_t>(arm7_overlays.entries[i].new_file_id));
        }
    }

    const std::uint32_t original_arm9_offset = header.read_u32le(0x20);
    std::uint32_t arm9_offset = align4(static_cast<std::uint32_t>(header.size()));
    arm9_offset = std::max(arm9_offset, original_arm9_offset);
    arm9_offset = std::max<std::uint32_t>(arm9_offset, kHeaderSize);

    std::uint32_t cursor = align4(arm9_offset + static_cast<std::uint32_t>(arm9.size()));
    const std::uint32_t arm9_table_offset = arm9_overlays.raw.empty() ? 0 : cursor;
    if (arm9_table_offset != 0) {
        cursor = align4(cursor + static_cast<std::uint32_t>(arm9_overlays.raw.size()));
    }

    const std::uint32_t arm7_offset = cursor;
    cursor = align4(cursor + static_cast<std::uint32_t>(arm7.size()));
    const std::uint32_t arm7_table_offset = arm7_overlays.raw.empty() ? 0 : cursor;
    if (arm7_table_offset != 0) {
        cursor = align4(cursor + static_cast<std::uint32_t>(arm7_overlays.raw.size()));
    }

    const std::uint32_t fnt_offset = cursor;
    cursor = align4(cursor + static_cast<std::uint32_t>(fnt.size()));
    const std::uint32_t fat_offset = files.empty() ? 0 : cursor;
    const std::uint32_t fat_size = static_cast<std::uint32_t>(files.size() * 8);
    cursor = align4(cursor + fat_size);
    const std::uint32_t banner_offset = banner.empty() ? 0 : cursor;
    if (banner_offset != 0) cursor = align4(cursor + static_cast<std::uint32_t>(banner.size()));

    std::uint32_t data_cursor = cursor;
    for (FileEntry& file : files) {
        file.data_offset = align4(data_cursor);
        data_cursor = file.data_offset + file.size;
    }
    const std::uint32_t total_size = align4(data_cursor);
    if (total_size == 0) throw Error("NDS ROM would be empty");

    header.resize(arm9_offset, 0);
    header.write_u32le(0x20, arm9_offset);
    header.write_u32le(0x2C, static_cast<std::uint32_t>(arm9.size()));
    header.write_u32le(0x30, arm7_offset);
    header.write_u32le(0x3C, static_cast<std::uint32_t>(arm7.size()));
    header.write_u32le(0x40, fnt_offset);
    header.write_u32le(0x44, static_cast<std::uint32_t>(fnt.size()));
    header.write_u32le(0x48, fat_offset);
    header.write_u32le(0x4C, fat_size);
    header.write_u32le(0x50, arm9_table_offset);
    header.write_u32le(0x54, static_cast<std::uint32_t>(arm9_overlays.raw.size()));
    header.write_u32le(0x58, arm7_table_offset);
    header.write_u32le(0x5C, static_cast<std::uint32_t>(arm7_overlays.raw.size()));
    header.write_u32le(0x68, banner_offset);
    header.write_u32le(0x80, total_size);
    header.write_u32le(0x84, arm9_offset >= kDefaultHeaderRegion ? kDefaultHeaderRegion
                                                                 : arm9_offset);

    if (arm9_offset == kDefaultHeaderRegion && arm9.size() >= 0x4000) {
        header.write_u16le(0x6C, crc16_nds(arm9.data(), 0x4000));
    }

    std::uint8_t needed_capacity = 0;
    std::uint64_t capacity_bytes = 0x20000ULL;
    while (capacity_bytes < total_size && needed_capacity < 40) {
        capacity_bytes <<= 1;
        ++needed_capacity;
    }
    if (header.at(0x14) < needed_capacity) header.set(0x14, needed_capacity);

    header.write_u16le(0x15C, nds_logo_crc(header));
    header.write_u16le(0x15E, nds_header_crc(header));

    ByteBuffer fat = ByteBuffer::zeros(fat_size);
    for (const FileEntry& file : files) {
        fat.write_u32le(file.file_id * 8, file.data_offset);
        fat.write_u32le(file.file_id * 8 + 4, file.data_offset + file.size);
    }

    ByteBuffer rom = ByteBuffer::zeros(total_size);
    rom.copy_from(0, header, 0, header.size());
    rom.copy_from(arm9_offset, arm9, 0, arm9.size());
    if (arm9_table_offset != 0) {
        rom.copy_from(arm9_table_offset, arm9_overlays.raw, 0, arm9_overlays.raw.size());
    }
    rom.copy_from(arm7_offset, arm7, 0, arm7.size());
    if (arm7_table_offset != 0) {
        rom.copy_from(arm7_table_offset, arm7_overlays.raw, 0, arm7_overlays.raw.size());
    }
    rom.copy_from(fnt_offset, fnt, 0, fnt.size());
    if (!files.empty()) rom.copy_from(fat_offset, fat, 0, fat.size());
    if (banner_offset != 0) rom.copy_from(banner_offset, banner, 0, banner.size());

    if (progress) progress->set_total(files.size() + 2);
    for (const FileEntry& file : files) {
        const ByteBuffer data = ByteBuffer::read_file(file.source);
        if (data.size() != file.size) {
            throw Error("File changed while packing: " + file.source.string());
        }
        if (!data.empty()) rom.copy_from(file.data_offset, data, 0, data.size());
        if (progress) progress->advance();
    }

    rom.write_file(output);
    if (progress) {
        progress->advance();
        progress->finish();
    }
}

} // namespace repacker
