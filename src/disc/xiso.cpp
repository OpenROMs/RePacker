#include "repacker/disc/xiso.h"

#include "repacker/checksum.h"
#include "repacker/error.h"
#include "repacker/json.h"
#include "repacker/path_utils.h"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <memory>
#include <set>

namespace repacker {
namespace {

constexpr std::uint32_t kSectorSize = 2048;
constexpr std::uint32_t kHeaderSector = 32;
constexpr std::size_t kHeaderOffset = static_cast<std::size_t>(kHeaderSector) * kSectorSize;
constexpr std::uint32_t kFirstDirectorySector = 33;
constexpr const char* kMagic = "MICROSOFT*XBOX*MEDIA";
constexpr std::size_t kMagicLength = 20;
constexpr std::uint8_t kAttributeDirectory = 0x10;
constexpr std::uint8_t kAttributeFile = 0x20;

std::uint32_t sectors_for(std::uint64_t bytes) {
    return static_cast<std::uint32_t>((bytes + kSectorSize - 1) / kSectorSize);
}

std::size_t entry_size(std::size_t name_length) { return (14 + name_length + 3) & ~std::size_t(3); }

std::string xiso_name(std::string name) {
    for (char& c : name) {
        const unsigned char value = static_cast<unsigned char>(c);
        if (value < 0x20 || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' ||
            c == '"' || c == '<' || c == '>' || c == '|') {
            c = '_';
        }
    }
    while (!name.empty() && (name.back() == ' ' || name.back() == '.')) name.pop_back();
    if (name.empty()) name = "FILE";
    if (name.size() > 42) name.resize(42);
    return name;
}

struct XisoNode {
    std::string name;
    std::string source_name;
    bool is_directory = false;
    fs::path source;
    std::uint32_t lba = 0;
    std::uint32_t byte_size = 0;
    std::uint32_t sectors = 0;
    std::size_t entry_offset = 0;
    int left = -1;
    int right = -1;
    std::vector<std::unique_ptr<XisoNode>> children;
};

std::unique_ptr<XisoNode> build_tree(const fs::path& directory, const fs::path& root,
                                     bool is_root) {
    auto node = std::make_unique<XisoNode>();
    node->is_directory = true;
    node->source = directory;
    node->name = is_root ? "" : xiso_name(directory.filename().string());
    node->source_name = is_root ? "" : directory.filename().string();

    std::set<std::string> used;
    for (const fs::path& entry : list_directory(directory)) {
        if (entry == root / "repacker.json" || entry == root / "system_area.bin") continue;
        std::error_code error;
        if (fs::is_directory(entry, error)) {
            auto child = build_tree(entry, root, false);
            std::string candidate = child->name;
            int suffix = 1;
            while (!used.insert(candidate).second) {
                candidate = child->name.substr(0, 38) + "_" + std::to_string(suffix++);
            }
            child->name = candidate;
            node->children.push_back(std::move(child));
        } else if (fs::is_regular_file(entry, error)) {
            auto file = std::make_unique<XisoNode>();
            file->is_directory = false;
            file->source = entry;
            file->source_name = entry.filename().string();
            file->name = xiso_name(file->source_name);
            std::string candidate = file->name;
            int suffix = 1;
            while (!used.insert(candidate).second) {
                candidate = file->name.substr(0, 38) + "_" + std::to_string(suffix++);
            }
            file->name = candidate;
            const std::uint64_t size = repacker::file_size(entry);
            if (size > 0xFFFFFFFFULL) throw Error("File is too large for XDVDFS: " + candidate);
            file->byte_size = static_cast<std::uint32_t>(size);
            node->children.push_back(std::move(file));
        }
    }

    std::sort(node->children.begin(), node->children.end(),
              [](const std::unique_ptr<XisoNode>& a, const std::unique_ptr<XisoNode>& b) {
                  return uppercase(a->name) < uppercase(b->name);
              });

    std::size_t total = 0;
    for (const auto& child : node->children) total += entry_size(child->name.size());
    if (total > 0xFFFFFFFFULL) throw Error("Directory is too large for XDVDFS");
    node->byte_size = static_cast<std::uint32_t>(total);
    node->sectors = sectors_for(total);
    return node;
}

int build_balanced_tree(std::vector<std::unique_ptr<XisoNode>>& children, int low, int high) {
    if (low > high) return -1;
    const int middle = low + (high - low) / 2;
    children[static_cast<std::size_t>(middle)]->left =
        build_balanced_tree(children, low, middle - 1);
    children[static_cast<std::size_t>(middle)]->right =
        build_balanced_tree(children, middle + 1, high);
    return middle;
}

// XDVDFS readers start at directory offset zero, so the tree root must be the
// first serialized entry. Pre-order assignment guarantees that.
void assign_entry_offsets(std::vector<std::unique_ptr<XisoNode>>& children, int index,
                          std::size_t& cursor) {
    if (index < 0) return;
    XisoNode* node = children[static_cast<std::size_t>(index)].get();
    node->entry_offset = cursor;
    cursor += entry_size(node->name.size());
    assign_entry_offsets(children, node->left, cursor);
    assign_entry_offsets(children, node->right, cursor);
}

void collect_directories(XisoNode* node, std::vector<XisoNode*>& ordered) {
    ordered.push_back(node);
    for (auto& child : node->children) {
        if (child->is_directory) collect_directories(child.get(), ordered);
    }
}

void collect_files(XisoNode* node, std::vector<XisoNode*>& ordered) {
    for (auto& child : node->children) {
        if (child->is_directory) {
            collect_files(child.get(), ordered);
        } else {
            ordered.push_back(child.get());
        }
    }
}

} // namespace

bool XisoImage::looks_like(const ByteBuffer& image) {
    return image.size() >= kHeaderOffset + kMagicLength &&
           image.starts_with(kHeaderOffset, kMagic);
}

void XisoImage::parse(const ByteBuffer& image) {
    if (!looks_like(image)) throw Error("Not an Xbox XDVDFS image (missing MICROSOFT*XBOX*MEDIA)");
    image_ = image;
    root_sector_ = image_.read_u32le(kHeaderOffset + 20);
    root_size_ = image_.read_u32le(kHeaderOffset + 24);
    if (root_size_ == 0) return;
    if (static_cast<std::uint64_t>(root_sector_) * kSectorSize + root_size_ > image_.size()) {
        throw Error("XISO root directory lies outside the image");
    }
    visited_directories_.push_back(root_sector_);
    parse_directory(root_sector_, root_size_, "", 0);
}

void XisoImage::parse_directory(std::uint32_t sector, std::uint32_t size,
                                const std::string& prefix, int depth) {
    if (depth > 64) throw Error("XISO directory nesting is too deep");
    if (size == 0) return;
    const std::uint64_t begin = static_cast<std::uint64_t>(sector) * kSectorSize;
    if (begin + size > image_.size()) throw Error("XISO directory lies outside the image");
    const ByteBuffer directory = image_.slice(static_cast<std::size_t>(begin), size);

    struct RawEntry {
        std::string name;
        bool is_directory = false;
        std::uint32_t sector = 0;
        std::uint32_t size = 0;
    };
    std::vector<RawEntry> raw;
    std::set<std::uint32_t> visited_offsets;

    std::function<void(std::uint32_t)> walk = [&](std::uint32_t offset) {
        if (offset + 14 > directory.size()) return;
        if (!visited_offsets.insert(offset).second) return;
        const std::uint16_t left = directory.read_u16le(offset);
        const std::uint16_t right = directory.read_u16le(offset + 2);
        const std::uint8_t name_length = directory.at(offset + 13);
        if (name_length == 0 || offset + 14 + name_length > directory.size()) return;
        if (left != 0) walk(static_cast<std::uint32_t>(left) * 4);
        RawEntry entry;
        entry.sector = directory.read_u32le(offset + 4);
        entry.size = directory.read_u32le(offset + 8);
        entry.is_directory = (directory.at(offset + 12) & kAttributeDirectory) != 0;
        entry.name.assign(reinterpret_cast<const char*>(directory.data() + offset + 14),
                          name_length);
        raw.push_back(std::move(entry));
        if (right != 0) walk(static_cast<std::uint32_t>(right) * 4);
    };
    walk(0);

    if (raw.empty() && size >= 14) {
        for (std::size_t offset = 0; offset + 14 <= directory.size(); offset += 4) {
            const std::uint8_t name_length = directory.at(offset + 13);
            if (name_length == 0) break;
            if (offset + 14 + name_length > directory.size()) break;
            RawEntry entry;
            entry.sector = directory.read_u32le(offset + 4);
            entry.size = directory.read_u32le(offset + 8);
            entry.is_directory = (directory.at(offset + 12) & kAttributeDirectory) != 0;
            entry.name.assign(reinterpret_cast<const char*>(directory.data() + offset + 14),
                              name_length);
            raw.push_back(std::move(entry));
        }
    }

    for (const RawEntry& entry : raw) {
        const std::string path = prefix.empty() ? entry.name : prefix + "/" + entry.name;
        XisoEntry converted;
        converted.path = path;
        converted.is_directory = entry.is_directory;
        converted.sector = entry.sector;
        converted.size = entry.size;
        entries_.push_back(converted);
        if (entry.is_directory) {
            if (std::find(visited_directories_.begin(), visited_directories_.end(),
                          entry.sector) != visited_directories_.end()) {
                continue;
            }
            visited_directories_.push_back(entry.sector);
            parse_directory(entry.sector, entry.size, path, depth + 1);
        }
    }
}

const XisoEntry* XisoImage::find(const std::string& path) const {
    for (const XisoEntry& entry : entries_) {
        if (entry.path == path) return &entry;
    }
    return nullptr;
}

ByteBuffer XisoImage::extract(const XisoEntry& entry) const {
    if (entry.is_directory) throw Error("Cannot extract a directory as a file: " + entry.path);
    const std::uint64_t begin = static_cast<std::uint64_t>(entry.sector) * kSectorSize;
    if (begin + entry.size > image_.size()) throw Error("XISO file lies outside the image");
    return image_.slice(static_cast<std::size_t>(begin), entry.size);
}

ByteBuffer XisoImage::extract(const std::string& path) const {
    const XisoEntry* entry = find(path);
    if (!entry) throw Error("File not found in XISO image: " + path);
    return extract(*entry);
}

void unpack_xiso(const fs::path& image_path, const fs::path& output_dir, Progress* progress) {
    XisoImage image;
    image.parse(ByteBuffer::read_file(image_path));
    ensure_directory(output_dir);

    const std::size_t system_bytes = std::min<std::size_t>(kHeaderOffset, image.image().size());
    image.image().slice(0, system_bytes).write_file(output_dir / "system_area.bin");

    if (progress) progress->set_total(static_cast<std::uint64_t>(image.entries().size()) + 2);

    Json files = Json::array();
    for (const XisoEntry& entry : image.entries()) {
        if (entry.is_directory) {
            ensure_directory(safe_join(output_dir, entry.path));
            continue;
        }
        const ByteBuffer data = image.extract(entry);
        const fs::path target = safe_join(output_dir, entry.path);
        ensure_directory(target.parent_path());
        data.write_file(target);
        char checksum[9];
        std::snprintf(checksum, sizeof(checksum), "%08x", crc32(data));
        Json file = Json::object();
        file.set("path", entry.path);
        file.set("size", static_cast<std::uint64_t>(entry.size));
        file.set("crc32", checksum);
        files.push(std::move(file));
        if (progress) progress->advance();
    }

    Json metadata = Json::object();
    metadata.set("format", "xiso");
    metadata.set("console", "xbox");
    metadata.set("sector_size", static_cast<std::uint64_t>(kSectorSize));
    metadata.set("system_area", "system_area.bin");
    metadata.set("files", std::move(files));
    write_text_file(output_dir / "repacker.json", metadata.dump(2) + "\n");
    if (progress) {
        progress->advance();
        progress->finish();
    }
}

void pack_xiso(const fs::path& directory, const fs::path& output, Progress* progress) {
    if (!fs::is_directory(directory)) throw Error("XISO pack input is not a directory");
    const fs::path root = directory;

    auto root_node = build_tree(root, root, true);
    std::vector<XisoNode*> directories;
    collect_directories(root_node.get(), directories);
    std::vector<XisoNode*> files;
    collect_files(root_node.get(), files);

    std::uint32_t next = kFirstDirectorySector;
    for (XisoNode* node : directories) {
        node->lba = next;
        next += node->sectors;
    }
    for (XisoNode* file : files) {
        file->lba = next;
        file->sectors = sectors_for(file->byte_size);
        next += file->sectors;
    }
    std::uint32_t volume_space_size = std::max<std::uint32_t>(next, 34);

    ByteBuffer image = ByteBuffer::zeros(static_cast<std::size_t>(volume_space_size) * kSectorSize);

    const fs::path system_area_path = root / "system_area.bin";
    if (fs::exists(system_area_path)) {
        const ByteBuffer system_area = ByteBuffer::read_file(system_area_path);
        if (system_area.size() > kHeaderOffset) {
            throw Error("system_area.bin is larger than the 32-sector XDVDFS header area");
        }
        image.copy_from(0, system_area, 0, system_area.size());
    }

    image.copy_from(kHeaderOffset, ByteBuffer(kMagic), 0, kMagicLength);
    image.write_u32le(kHeaderOffset + 20, root_node->lba);
    image.write_u32le(kHeaderOffset + 24, root_node->byte_size);

    if (progress) progress->set_total(directories.size() + files.size() + 2);

    for (XisoNode* node : directories) {
        const int root_index =
            build_balanced_tree(node->children, 0, static_cast<int>(node->children.size()) - 1);
        if (root_index < 0) {
            if (progress) progress->advance();
            continue;
        }
        std::size_t entry_cursor = 0;
        assign_entry_offsets(node->children, root_index, entry_cursor);
        if (entry_cursor != node->byte_size) throw Error("XISO directory layout mismatch");
        const std::size_t base = static_cast<std::size_t>(node->lba) * kSectorSize;
        for (const auto& child : node->children) {
            const std::size_t offset = base + child->entry_offset;
            const std::uint16_t left =
                child->left >= 0
                    ? static_cast<std::uint16_t>(
                          node->children[static_cast<std::size_t>(child->left)]->entry_offset / 4)
                    : 0;
            const std::uint16_t right =
                child->right >= 0
                    ? static_cast<std::uint16_t>(
                          node->children[static_cast<std::size_t>(child->right)]->entry_offset / 4)
                    : 0;
            image.write_u16le(offset, left);
            image.write_u16le(offset + 2, right);
            image.write_u32le(offset + 4, child->lba);
            image.write_u32le(offset + 8, child->byte_size);
            image.set(offset + 12,
                      child->is_directory ? kAttributeDirectory : kAttributeFile);
            image.set(offset + 13, static_cast<std::uint8_t>(child->name.size()));
            for (std::size_t i = 0; i < child->name.size(); ++i) {
                image.set(offset + 14 + i, static_cast<std::uint8_t>(child->name[i]));
            }
        }
        if (progress) progress->advance();
    }

    for (XisoNode* file : files) {
        const ByteBuffer data = ByteBuffer::read_file(file->source);
        if (data.size() != file->byte_size) {
            throw Error("File changed while packing: " + file->source.string());
        }
        if (!data.empty()) {
            image.copy_from(static_cast<std::size_t>(file->lba) * kSectorSize, data, 0,
                            data.size());
        }
        if (progress) progress->advance();
    }

    image.write_file(output);
    if (progress) {
        progress->advance();
        progress->finish();
    }
}

} // namespace repacker
