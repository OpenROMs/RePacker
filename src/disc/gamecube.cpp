#include "repacker/disc/gamecube.h"

#include "repacker/error.h"
#include "repacker/json.h"
#include "repacker/path_utils.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace repacker {
namespace {

constexpr std::uint32_t kBootSize = 0x440;
constexpr std::uint32_t kBi2Size = 0x2000;
constexpr std::uint32_t kHeaderSize = kBootSize + kBi2Size;
constexpr std::uint32_t kApploaderOffset = 0x2440;
constexpr std::uint32_t kDolOffsetField = 0x420;
constexpr std::uint32_t kFstOffsetField = 0x424;
constexpr std::uint32_t kFstSizeField = 0x428;
constexpr std::uint32_t kFstMaxField = 0x42C;
constexpr std::uint32_t kUserPositionField = 0x430;
constexpr std::uint32_t kUserLengthField = 0x434;
constexpr std::uint32_t kGameCubeMagic = 0xC2339F3D;

std::uint32_t align_up(std::uint32_t value, std::uint32_t alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}

std::string read_name(const ByteBuffer& image, std::uint32_t fst_offset, std::uint32_t fst_size,
                      std::uint32_t name_offset) {
    if (name_offset >= fst_size) throw Error("GameCube FST name offset is outside fst.bin");
    std::string name;
    for (std::uint32_t i = name_offset; i < fst_size; ++i) {
        const char c = static_cast<char>(image.at(fst_offset + i));
        if (c == '\0') return name;
        name.push_back(c);
    }
    throw Error("GameCube FST name is not null-terminated");
}

std::uint32_t dol_size(const ByteBuffer& image, std::uint32_t dol_offset,
                       std::uint32_t limit) {
    if (static_cast<std::uint64_t>(dol_offset) + 0x100 > image.size()) {
        throw Error("GameCube main.dol header is outside the image");
    }
    std::uint32_t end = 0x100;
    for (std::uint32_t i = 0; i < 7; ++i) {
        const std::uint32_t offset = image.read_u32be(dol_offset + i * 4);
        const std::uint32_t size = image.read_u32be(dol_offset + 0x38 + i * 4);
        if (size != 0) end = std::max(end, offset + size);
    }
    for (std::uint32_t i = 0; i < 11; ++i) {
        const std::uint32_t offset = image.read_u32be(dol_offset + 0x54 + i * 4);
        const std::uint32_t size = image.read_u32be(dol_offset + 0xAC + i * 4);
        if (size != 0) end = std::max(end, offset + size);
    }
    if (static_cast<std::uint64_t>(dol_offset) + end > image.size()) {
        throw Error("GameCube main.dol extends past the image");
    }
    if (limit != 0 && dol_offset + end > limit) {
        throw Error("GameCube main.dol overlaps the FST");
    }
    return align_up(end, 0x20);
}

struct Node {
    bool directory = false;
    std::string name;
    fs::path source;
    std::vector<Node> children;
    std::uint32_t index = 0;
    std::uint32_t parent = 0;
    std::uint32_t next = 0;
    std::uint32_t offset = 0;
    std::uint32_t size = 0;
    std::uint32_t name_offset = 0;
};

Node scan_directory(const fs::path& path) {
    Node node;
    node.directory = true;
    node.name = path.filename().generic_string();
    for (const fs::path& entry : list_directory(path)) {
        if (fs::is_directory(entry)) {
            node.children.push_back(scan_directory(entry));
        } else {
            Node file;
            file.directory = false;
            file.name = entry.filename().generic_string();
            file.source = entry;
            file.size = static_cast<std::uint32_t>(repacker::file_size(entry));
            node.children.push_back(std::move(file));
        }
    }
    return node;
}

struct FilePlacement {
    fs::path source;
    std::uint32_t offset = 0;
    std::uint32_t size = 0;
};

struct BuiltFst {
    ByteBuffer data;
    std::vector<FilePlacement> files;
    std::uint32_t end = 0;
};

BuiltFst build_fst(const fs::path& files_dir, std::uint32_t data_start) {
    Node root;
    root.directory = true;
    root.name = "";
    for (const fs::path& entry : list_directory(files_dir)) {
        if (fs::is_directory(entry)) {
            root.children.push_back(scan_directory(entry));
        } else {
            Node file;
            file.directory = false;
            file.name = entry.filename().generic_string();
            file.source = entry;
            file.size = static_cast<std::uint32_t>(repacker::file_size(entry));
            root.children.push_back(std::move(file));
        }
    }

    std::vector<Node*> flat;
    flat.push_back(&root);
    root.index = 0;
    std::function<void(Node&)> flatten = [&](Node& parent) {
        for (Node& child : parent.children) {
            child.index = static_cast<std::uint32_t>(flat.size());
            child.parent = parent.index;
            flat.push_back(&child);
            if (child.directory) {
                flatten(child);
                child.next = static_cast<std::uint32_t>(flat.size());
            }
        }
    };
    flatten(root);
    root.next = static_cast<std::uint32_t>(flat.size());

    const std::uint32_t entry_bytes = static_cast<std::uint32_t>(flat.size() * 12);
    std::string names;
    for (std::size_t i = 1; i < flat.size(); ++i) {
        flat[i]->name_offset = entry_bytes + static_cast<std::uint32_t>(names.size());
        names += flat[i]->name;
        names.push_back('\0');
    }

    BuiltFst result;
    result.data = ByteBuffer::zeros(align_up(entry_bytes + static_cast<std::uint32_t>(names.size()),
                                             0x20));
    std::uint32_t cursor = align_up(data_start, 0x20);
    for (Node* node : flat) {
        if (node->directory) continue;
        node->offset = cursor;
        cursor = align_up(cursor + node->size, 0x20);
        result.files.push_back({node->source, node->offset, node->size});
    }
    result.end = cursor;

    for (std::size_t i = 0; i < flat.size(); ++i) {
        const Node& node = *flat[i];
        std::uint32_t word = 0;
        if (node.directory) {
            word = 0x01000000U | (i == 0 ? 0 : node.name_offset);
        } else {
            word = 0x02000000U | node.name_offset;
        }
        const std::uint32_t entry_offset = static_cast<std::uint32_t>(i * 12);
        result.data.write_u32be(entry_offset, word);
        if (node.directory) {
            result.data.write_u32be(entry_offset + 4, i == 0 ? 0 : node.parent);
            result.data.write_u32be(entry_offset + 8, i == 0 ? root.next : node.next);
        } else {
            result.data.write_u32be(entry_offset + 4, node.offset);
            result.data.write_u32be(entry_offset + 8, node.size);
        }
    }
    result.data.copy_from(entry_bytes, ByteBuffer::from_string(names), 0, names.size());
    return result;
}

void write_entry(ByteBuffer& image, std::uint32_t offset, const ByteBuffer& data) {
    if (static_cast<std::uint64_t>(offset) + data.size() > image.size()) {
        throw Error("GameCube output layout exceeds the allocated image");
    }
    image.copy_from(offset, data, 0, data.size());
}

} // namespace

bool is_gamecube_image(const ByteBuffer& image) {
    return image.size() >= kHeaderSize && image.read_u32be(0x1C) == kGameCubeMagic;
}

void unpack_gamecube(const fs::path& image_path, const fs::path& output_dir, Progress* progress) {
    const ByteBuffer image = ByteBuffer::read_file(image_path);
    if (!is_gamecube_image(image)) throw Error("Not a GameCube disc image");

    const std::uint32_t dol_offset = image.read_u32be(kDolOffsetField);
    const std::uint32_t fst_offset = image.read_u32be(kFstOffsetField);
    const std::uint32_t fst_size = image.read_u32be(kFstSizeField);
    if (fst_offset >= image.size() || fst_size == 0 ||
        static_cast<std::uint64_t>(fst_offset) + fst_size > image.size()) {
        throw Error("GameCube FST range is invalid");
    }
    if (dol_offset >= fst_offset) throw Error("GameCube DOL offset is invalid");
    const std::uint32_t dol_length = dol_size(image, dol_offset, fst_offset);

    const std::uint32_t apploader_size =
        align_up(0x20 + image.read_u32be(kApploaderOffset + 0x14) +
                     image.read_u32be(kApploaderOffset + 0x18),
                 0x20);
    if (static_cast<std::uint64_t>(kApploaderOffset) + apploader_size > image.size()) {
        throw Error("GameCube apploader extends past the image");
    }

    ensure_directory(output_dir / "sys");
    ensure_directory(output_dir / "files");
    if (progress) progress->set_total(6);

    image.slice(0, kBootSize).write_file(output_dir / "sys" / "boot.bin");
    image.slice(kBootSize, kBi2Size).write_file(output_dir / "sys" / "bi2.bin");
    if (progress) progress->advance();

    image.slice(kApploaderOffset, apploader_size).write_file(output_dir / "sys" / "apploader.img");
    image.slice(dol_offset, dol_length).write_file(output_dir / "sys" / "main.dol");
    if (progress) progress->advance();

    image.slice(fst_offset, fst_size).write_file(output_dir / "sys" / "fst.bin");
    if (progress) progress->advance();

    const std::uint32_t count = image.read_u32be(fst_offset + 8);
    if (count == 0 || count > fst_size / 12) throw Error("GameCube FST entry count is invalid");
    struct Entry {
        bool directory = false;
        std::string name;
        std::uint32_t parent = 0;
        std::uint32_t next = 0;
        std::uint32_t offset = 0;
        std::uint32_t size = 0;
    };
    std::vector<Entry> entries(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint32_t entry_offset = fst_offset + i * 12;
        const std::uint32_t word = image.read_u32be(entry_offset);
        entries[i].directory = (word >> 24) == 0x01;
        entries[i].name = read_name(image, fst_offset, fst_size, word & 0x00FFFFFFU);
        if (entries[i].directory) {
            entries[i].parent = image.read_u32be(entry_offset + 4);
            entries[i].next = image.read_u32be(entry_offset + 8);
        } else {
            entries[i].offset = image.read_u32be(entry_offset + 4);
            entries[i].size = image.read_u32be(entry_offset + 8);
        }
    }

    std::vector<std::string> directory_paths(count);
    directory_paths[0] = "";
    for (std::uint32_t i = 1; i < count; ++i) {
        if (!entries[i].directory) continue;
        if (entries[i].parent >= i) throw Error("GameCube FST directory parent is invalid");
        directory_paths[i] = directory_paths[entries[i].parent] + entries[i].name + "/";
        ensure_directory(safe_join(output_dir / "files", directory_paths[i]));
    }
    if (progress) progress->advance();

    for (std::uint32_t i = 1; i < count; ++i) {
        if (entries[i].directory) continue;
        std::uint32_t parent = 0;
        for (std::uint32_t j = 1; j < count; ++j) {
            if (!entries[j].directory) continue;
            if (j < i && i < entries[j].next && j > parent) parent = j;
        }
        const std::string relative = directory_paths[parent] + entries[i].name;
        if (static_cast<std::uint64_t>(entries[i].offset) + entries[i].size > image.size()) {
            throw Error("GameCube file extends past the image: " + relative);
        }
        const fs::path target = safe_join(output_dir / "files", relative);
        ensure_directory(target.parent_path());
        image.slice(entries[i].offset, entries[i].size).write_file(target);
    }
    if (progress) {
        progress->advance();
        progress->advance();
        progress->finish();
    }
}

void pack_gamecube(const fs::path& directory, const fs::path& output, Progress* progress) {
    const fs::path sys = directory / "sys";
    const fs::path files = directory / "files";
    if (!fs::exists(sys / "boot.bin") || !fs::exists(sys / "bi2.bin") ||
        !fs::exists(sys / "apploader.img") || !fs::exists(sys / "main.dol") ||
        !fs::is_directory(files)) {
        throw Error("GameCube pack input is missing sys/ or files/");
    }

    ByteBuffer boot = ByteBuffer::read_file(sys / "boot.bin");
    const ByteBuffer bi2 = ByteBuffer::read_file(sys / "bi2.bin");
    const ByteBuffer apploader = ByteBuffer::read_file(sys / "apploader.img");
    const ByteBuffer dol = ByteBuffer::read_file(sys / "main.dol");
    if (boot.size() != kBootSize) throw Error("sys/boot.bin must be exactly 0x440 bytes");
    if (bi2.size() != kBi2Size) throw Error("sys/bi2.bin must be exactly 0x2000 bytes");
    if (boot.read_u32be(0x1C) != kGameCubeMagic) throw Error("sys/boot.bin has no GameCube magic");

    const std::uint32_t dol_offset = align_up(kApploaderOffset + static_cast<std::uint32_t>(apploader.size()), 0x20);
    const std::uint32_t fst_offset = align_up(dol_offset + static_cast<std::uint32_t>(dol.size()), 0x20);
    const BuiltFst placeholder = build_fst(files, 0);
    const std::uint32_t fst_size = static_cast<std::uint32_t>(placeholder.data.size());
    const std::uint32_t data_start = align_up(fst_offset + fst_size, 0x20);
    const BuiltFst built = build_fst(files, data_start);

    boot.write_u32be(kDolOffsetField, dol_offset);
    boot.write_u32be(kFstOffsetField, fst_offset);
    boot.write_u32be(kFstSizeField, fst_size);
    boot.write_u32be(kFstMaxField, fst_size);
    boot.write_u32be(kUserPositionField, data_start);
    boot.write_u32be(kUserLengthField, built.end - data_start);

    ByteBuffer image = ByteBuffer::zeros(built.end);
    write_entry(image, 0, boot);
    write_entry(image, kBootSize, bi2);
    write_entry(image, kApploaderOffset, apploader);
    write_entry(image, dol_offset, dol);
    write_entry(image, fst_offset, built.data);
    for (const FilePlacement& placement : built.files) {
        const ByteBuffer contents = ByteBuffer::read_file(placement.source);
        if (contents.size() != placement.size) throw Error("GameCube file changed while packing");
        write_entry(image, placement.offset, contents);
    }

    if (output.has_parent_path()) ensure_directory(output.parent_path());
    image.write_file(output);
    if (progress) {
        progress->set_total(1);
        progress->advance();
        progress->finish();
    }
}

} // namespace repacker
