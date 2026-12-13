#include "repacker/disc/iso9660.h"

#include "repacker/checksum.h"
#include "repacker/error.h"
#include "repacker/json.h"
#include "repacker/path_utils.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <sstream>

namespace repacker {
namespace {

constexpr std::uint32_t kSectorSize = 2048;
constexpr std::uint32_t kPvdSector = 16;
constexpr std::uint32_t kSystemAreaSectors = 16;

std::string padded_string(const ByteBuffer& buffer, std::size_t offset, std::size_t length) {
    std::string value;
    value.reserve(length);
    for (std::size_t i = 0; i < length; ++i) {
        const char c = static_cast<char>(buffer.at(offset + i));
        if (c == '\0') break;
        value.push_back(c);
    }
    while (!value.empty() && (value.back() == ' ' || value.back() == '\0')) value.pop_back();
    return value;
}

void put_padded(ByteBuffer& buffer, std::size_t offset, std::size_t length,
                const std::string& text) {
    for (std::size_t i = 0; i < length; ++i) {
        buffer.set(offset + i, i < text.size() ? static_cast<std::uint8_t>(text[i]) : ' ');
    }
}

void put_u16_both(ByteBuffer& buffer, std::size_t offset, std::uint16_t value) {
    buffer.write_u16le(offset, value);
    buffer.write_u16be(offset + 2, value);
}

void put_u32_both(ByteBuffer& buffer, std::size_t offset, std::uint32_t value) {
    buffer.write_u32le(offset, value);
    buffer.write_u32be(offset + 4, value);
}

std::uint32_t sectors_for(std::uint64_t bytes) {
    return static_cast<std::uint32_t>((bytes + kSectorSize - 1) / kSectorSize);
}

std::string iso_identifier(std::string name, bool directory) {
    std::string result;
    for (unsigned char c : uppercase(std::move(name))) {
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.') {
            result.push_back(static_cast<char>(c));
        } else {
            result.push_back('_');
        }
    }
    while (!result.empty() && (result.front() == '.' || result.front() == ' ')) {
        result.erase(result.begin());
    }
    while (!result.empty() && (result.back() == '.' || result.back() == ' ')) result.pop_back();
    if (result.empty()) result = directory ? "DIR" : "FILE";
    if (result.size() > 31) result.resize(31);
    return result;
}

std::size_t record_size_for(std::size_t name_length) {
    return 33 + name_length + (name_length % 2 == 0 ? 1 : 0);
}

void write_record(ByteBuffer& buffer, std::size_t offset, const std::vector<std::uint8_t>& name,
                  bool directory, std::uint32_t extent, std::uint32_t size) {
    const std::size_t length = record_size_for(name.size());
    if (length > 255) throw Error("ISO9660 record name is too long");
    buffer.set(offset, static_cast<std::uint8_t>(length));
    buffer.set(offset + 1, 0);
    buffer.write_u32le(offset + 2, extent);
    buffer.write_u32be(offset + 6, extent);
    buffer.write_u32le(offset + 10, size);
    buffer.write_u32be(offset + 14, size);
    for (std::size_t i = 0; i < 7; ++i) buffer.set(offset + 18 + i, 0);
    buffer.set(offset + 25, directory ? 0x02 : 0x00);
    buffer.set(offset + 26, 0);
    buffer.set(offset + 27, 0);
    buffer.write_u16le(offset + 28, 1);
    buffer.write_u16be(offset + 30, 1);
    buffer.set(offset + 32, static_cast<std::uint8_t>(name.size()));
    for (std::size_t i = 0; i < name.size(); ++i) buffer.set(offset + 33 + i, name[i]);
    for (std::size_t i = name.size(); i < length - 33; ++i) buffer.set(offset + 33 + i, 0);
}

struct BuildNode {
    std::string name;
    std::string source_name;
    bool is_directory = false;
    fs::path source;
    std::uint32_t lba = 0;
    std::uint32_t byte_size = 0;
    std::uint32_t sectors = 0;
    int path_index = 0;
    int parent_index = 0;
    std::vector<std::unique_ptr<BuildNode>> children;
};

std::unique_ptr<BuildNode> build_tree(const fs::path& directory, const fs::path& root,
                                      bool is_root) {
    auto node = std::make_unique<BuildNode>();
    node->is_directory = true;
    node->source = directory;
    node->name = is_root ? "" : iso_identifier(directory.filename().string(), true);
    node->source_name = is_root ? "" : directory.filename().string();

    std::set<std::string> used;
    for (const fs::path& entry : list_directory(directory)) {
        const std::string filename = entry.filename().string();
        if (entry == root / "repacker.json" || entry == root / "system_area.bin" ||
            entry == root / "mode2.json" || entry == root / "sectors.bin" ||
            entry == root / "raw_form2.bin") {
            continue;
        }
        std::error_code error;
        if (fs::is_directory(entry, error)) {
            auto child = build_tree(entry, root, false);
            std::string candidate = child->name;
            int suffix = 1;
            while (!used.insert(candidate).second) {
                candidate = child->name.substr(0, 27) + "_" + std::to_string(suffix++);
            }
            child->name = candidate;
            node->children.push_back(std::move(child));
        } else if (fs::is_regular_file(entry, error)) {
            auto file = std::make_unique<BuildNode>();
            file->is_directory = false;
            file->source = entry;
            file->source_name = filename;
            file->name = iso_identifier(filename, false);
            std::string candidate = file->name;
            int suffix = 1;
            while (!used.insert(candidate).second) {
                candidate = file->name.substr(0, 27) + "_" + std::to_string(suffix++);
            }
            file->name = candidate;
            const std::uint64_t size = repacker::file_size(entry);
            if (size > 0xFFFFFFFFULL) throw Error("File is too large for ISO9660: " + filename);
            file->byte_size = static_cast<std::uint32_t>(size);
            node->children.push_back(std::move(file));
        }
    }

    std::sort(node->children.begin(), node->children.end(),
              [](const std::unique_ptr<BuildNode>& a, const std::unique_ptr<BuildNode>& b) {
                  if (a->name != b->name) return a->name < b->name;
                  return !a->is_directory && b->is_directory;
              });

    std::uint64_t total = record_size_for(1) + record_size_for(1);
    for (const auto& child : node->children) {
        const std::size_t name_length = child->is_directory ? child->name.size()
                                                            : child->name.size() + 2;
        total += record_size_for(name_length);
    }
    if (total > 0xFFFFFFFFULL) throw Error("Directory is too large for ISO9660");
    node->byte_size = static_cast<std::uint32_t>(total);
    node->sectors = sectors_for(total);
    return node;
}

void collect_directories(BuildNode* node, std::vector<BuildNode*>& ordered) {
    ordered.push_back(node);
    for (auto& child : node->children) {
        if (child->is_directory) collect_directories(child.get(), ordered);
    }
}

void collect_files(BuildNode* node, std::vector<BuildNode*>& ordered) {
    for (auto& child : node->children) {
        if (child->is_directory) {
            collect_files(child.get(), ordered);
        } else {
            ordered.push_back(child.get());
        }
    }
}

void assign_path_indices(BuildNode* root, std::vector<BuildNode*>& path_table_order) {
    std::vector<BuildNode*> queue;
    root->path_index = 1;
    root->parent_index = 1;
    queue.push_back(root);
    path_table_order.push_back(root);
    for (std::size_t index = 0; index < queue.size(); ++index) {
        BuildNode* parent = queue[index];
        for (auto& child : parent->children) {
            if (!child->is_directory) continue;
            child->parent_index = parent->path_index;
            child->path_index = static_cast<int>(path_table_order.size()) + 1;
            path_table_order.push_back(child.get());
            queue.push_back(child.get());
        }
    }
}

ByteBuffer build_path_table(const std::vector<BuildNode*>& directories, bool little_endian) {
    ByteBuffer table;
    for (const BuildNode* node : directories) {
        const bool is_root = node->path_index == 1;
        const std::string name = is_root ? std::string(1, '\0') : node->name;
        const std::size_t length = 8 + name.size() + (name.size() % 2 == 0 ? 0 : 1);
        ByteBuffer record = ByteBuffer::zeros(length);
        record.set(0, static_cast<std::uint8_t>(name.size()));
        record.set(1, 0);
        if (little_endian) {
            record.write_u32le(2, node->lba);
            record.write_u16le(6, static_cast<std::uint16_t>(node->parent_index));
        } else {
            record.write_u32be(2, node->lba);
            record.write_u16be(6, static_cast<std::uint16_t>(node->parent_index));
        }
        for (std::size_t i = 0; i < name.size(); ++i) {
            record.set(8 + i, static_cast<std::uint8_t>(name[i]));
        }
        table.append(record);
    }
    return table;
}

std::string read_metadata_string(const Json& metadata, const std::string& key,
                                 const std::string& fallback) {
    const Json* value = metadata.find(key);
    return value && value->is_string() ? value->as_string() : fallback;
}

} // namespace

bool Iso9660Image::looks_like(const ByteBuffer& image) {
    const std::size_t offset = static_cast<std::size_t>(kPvdSector) * kSectorSize;
    return image.size() >= offset + kSectorSize && image.at(offset) == 1 &&
           image.starts_with(offset + 1, "CD001");
}

void Iso9660Image::parse(const ByteBuffer& image) {
    if (!looks_like(image)) throw Error("Not an ISO9660 image (missing primary volume descriptor)");
    image_ = image;
    const std::size_t pvd = static_cast<std::size_t>(kPvdSector) * kSectorSize;

    sector_size_ = 2048;
    volume_space_size_ = image_.read_u32le(pvd + 80);
    system_id_ = padded_string(image_, pvd + 8, 32);
    volume_id_ = padded_string(image_, pvd + 40, 32);
    publisher_ = padded_string(image_, pvd + 318, 128);
    application_id_ = padded_string(image_, pvd + 574, 128);

    const std::size_t root = pvd + 156;
    const std::uint8_t root_length = image_.at(root);
    if (root_length < 34) throw Error("ISO9660 root directory record is malformed");
    root_extent_ = image_.read_u32le(root + 2);
    root_size_ = image_.read_u32le(root + 10);

    entries_.clear();
    visited_extents_.clear();
    visited_extents_.push_back(root_extent_);
    parse_directory(root_extent_, root_size_, "", 0);
}

void Iso9660Image::parse_directory(std::uint32_t extent, std::uint32_t size,
                                   const std::string& prefix, int depth) {
    if (depth > 64) throw Error("ISO9660 directory nesting is too deep");
    if (size == 0) return;
    const std::uint64_t begin = static_cast<std::uint64_t>(extent) * sector_size_;
    if (begin + size > image_.size()) throw Error("ISO9660 directory extent is outside the image");

    std::size_t position = 0;
    while (position < size) {
        const std::size_t absolute = static_cast<std::size_t>(begin) + position;
        const std::uint8_t length = image_.at(absolute);
        if (length == 0) {
            const std::size_t next = ((position / sector_size_) + 1) * sector_size_;
            if (next <= position) break;
            position = next;
            continue;
        }
        if (position + length > size) throw Error("ISO9660 directory record overruns its extent");
        const std::uint8_t name_length = image_.at(absolute + 32);
        if (33 + name_length > length) throw Error("ISO9660 directory record has a bad name");

        const std::uint32_t child_extent = image_.read_u32le(absolute + 2);
        const std::uint32_t child_size = image_.read_u32le(absolute + 10);
        const std::uint8_t flags = image_.at(absolute + 25);
        const bool is_directory = (flags & 0x02) != 0;

        if (!(name_length == 1 && (image_.at(absolute + 33) == 0x00 ||
                                   image_.at(absolute + 33) == 0x01))) {
            std::string name;
            name.reserve(name_length);
            for (std::size_t i = 0; i < name_length; ++i) {
                name.push_back(static_cast<char>(image_.at(absolute + 33 + i)));
            }
            const std::size_t version = name.find(';');
            if (version != std::string::npos) name.resize(version);
            const std::string path = prefix.empty() ? name : prefix + "/" + name;

            IsoEntry entry;
            entry.path = path;
            entry.is_directory = is_directory;
            entry.extent = child_extent;
            entry.size = child_size;
            entries_.push_back(entry);

            if (is_directory &&
                std::find(visited_extents_.begin(), visited_extents_.end(), child_extent) ==
                    visited_extents_.end()) {
                visited_extents_.push_back(child_extent);
                parse_directory(child_extent, child_size, path, depth + 1);
            }
        }
        position += length;
    }
}

const IsoEntry* Iso9660Image::find(const std::string& path) const {
    for (const IsoEntry& entry : entries_) {
        if (entry.path == path) return &entry;
    }
    return nullptr;
}

ByteBuffer Iso9660Image::extract(const IsoEntry& entry) const {
    if (entry.is_directory) throw Error("Cannot extract a directory as a file: " + entry.path);
    const std::uint64_t begin = static_cast<std::uint64_t>(entry.extent) * sector_size_;
    if (begin + entry.size > image_.size()) throw Error("ISO9660 file extent is outside the image");
    return image_.slice(static_cast<std::size_t>(begin), entry.size);
}

ByteBuffer Iso9660Image::extract(const std::string& path) const {
    const IsoEntry* entry = find(path);
    if (!entry) throw Error("File not found in ISO9660 image: " + path);
    return extract(*entry);
}

void unpack_iso9660(const fs::path& image_path, const fs::path& output_dir, Progress* progress) {
    Iso9660Image image;
    image.parse(ByteBuffer::read_file(image_path));
    ensure_directory(output_dir);

    const std::uint32_t system_bytes =
        std::min<std::uint32_t>(kSystemAreaSectors * kSectorSize,
                                static_cast<std::uint32_t>(image.image().size()));
    image.image().slice(0, system_bytes).write_file(output_dir / "system_area.bin");

    if (progress) progress->set_total(static_cast<std::uint64_t>(image.entries().size()) + 2);

    Json files = Json::array();
    for (const IsoEntry& entry : image.entries()) {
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
    metadata.set("format", "iso9660");
    metadata.set("console", "unknown");
    metadata.set("sector_size", static_cast<std::uint64_t>(image.sector_size()));
    metadata.set("volume_space_size", static_cast<std::uint64_t>(image.volume_space_size()));
    metadata.set("volume_id", image.volume_id());
    metadata.set("system_id", image.system_id());
    metadata.set("publisher", image.publisher());
    metadata.set("application", image.application_id());
    metadata.set("system_area", "system_area.bin");
    metadata.set("files", std::move(files));
    write_text_file(output_dir / "repacker.json", metadata.dump(2) + "\n");
    if (progress) {
        progress->advance();
        progress->finish();
    }
}

void pack_iso9660(const fs::path& directory, const fs::path& output, Progress* progress) {
    if (!fs::is_directory(directory)) throw Error("ISO9660 pack input is not a directory");
    const fs::path root = directory;

    Json metadata = Json::object();
    if (fs::exists(root / "repacker.json")) {
        try {
            metadata = Json::parse(read_text_file(root / "repacker.json"));
        } catch (const Error&) {
            metadata = Json::object();
        }
    }

    auto root_node = build_tree(root, root, true);
    std::vector<BuildNode*> directories;
    collect_directories(root_node.get(), directories);
    std::vector<BuildNode*> path_table_order;
    assign_path_indices(root_node.get(), path_table_order);

    std::vector<BuildNode*> files;
    collect_files(root_node.get(), files);

    const ByteBuffer l_path = build_path_table(path_table_order, true);
    const ByteBuffer m_path = build_path_table(path_table_order, false);
    const std::uint32_t path_sectors = sectors_for(l_path.size());
    if (path_sectors == 0) throw Error("ISO9660 path table is empty");

    const std::uint32_t l_path_lba = 18;
    const std::uint32_t m_path_lba = l_path_lba + path_sectors;
    std::uint32_t next = m_path_lba + path_sectors;

    for (BuildNode* node : path_table_order) {
        node->lba = next;
        next += node->sectors;
    }
    for (BuildNode* file : files) {
        file->lba = next;
        file->sectors = sectors_for(file->byte_size);
        next += file->sectors;
    }
    const std::uint32_t volume_space_size = next;

    ByteBuffer image = ByteBuffer::zeros(static_cast<std::size_t>(volume_space_size) * kSectorSize);

    const fs::path system_area_path = root / "system_area.bin";
    if (fs::exists(system_area_path)) {
        const ByteBuffer system_area = ByteBuffer::read_file(system_area_path);
        if (system_area.size() > kSystemAreaSectors * kSectorSize) {
            throw Error("system_area.bin is larger than the 16-sector ISO9660 system area");
        }
        image.copy_from(0, system_area, 0, system_area.size());
    }

    const std::size_t pvd = static_cast<std::size_t>(kPvdSector) * kSectorSize;
    image.set(pvd, 1);
    image.copy_from(pvd + 1, ByteBuffer("CD001"), 0, 5);
    image.set(pvd + 6, 1);
    put_padded(image, pvd + 8, 32, read_metadata_string(metadata, "system_id", ""));
    put_padded(image, pvd + 40, 32, read_metadata_string(metadata, "volume_id", "REPACKER"));
    put_u32_both(image, pvd + 80, volume_space_size);
    put_u16_both(image, pvd + 120, 1);
    put_u16_both(image, pvd + 124, 1);
    put_u16_both(image, pvd + 128, static_cast<std::uint16_t>(kSectorSize));
    put_u32_both(image, pvd + 132, static_cast<std::uint32_t>(l_path.size()));
    image.write_u32le(pvd + 140, l_path_lba);
    image.write_u32le(pvd + 144, 0);
    image.write_u32be(pvd + 148, m_path_lba);
    image.write_u32be(pvd + 152, 0);

    {
        std::vector<std::uint8_t> name = {0x00};
        write_record(image, pvd + 156, name, true, root_node->lba, root_node->byte_size);
    }

    put_padded(image, pvd + 190, 128, "OPENROMS");
    put_padded(image, pvd + 318, 128, read_metadata_string(metadata, "publisher", ""));
    put_padded(image, pvd + 446, 128, "OPENROM REPACKER");
    put_padded(image, pvd + 574, 128,
               read_metadata_string(metadata, "application", "OPENROM REPACKER 1.2.0"));
    for (std::size_t offset : {pvd + 702, pvd + 739, pvd + 776}) put_padded(image, offset, 37, "");
    for (std::size_t offset : {pvd + 813, pvd + 830, pvd + 847, pvd + 864}) {
        put_padded(image, offset, 16, "1980010100000000");
        image.set(offset + 16, 0);
    }
    image.set(pvd + 881, 1);

    const std::size_t terminator = static_cast<std::size_t>(17) * kSectorSize;
    image.set(terminator, 255);
    image.copy_from(terminator + 1, ByteBuffer("CD001"), 0, 5);
    image.set(terminator + 6, 1);

    image.copy_from(static_cast<std::size_t>(l_path_lba) * kSectorSize, l_path, 0, l_path.size());
    image.copy_from(static_cast<std::size_t>(m_path_lba) * kSectorSize, m_path, 0, m_path.size());

    if (progress) progress->set_total(directories.size() + files.size() + 2);

    for (BuildNode* node : path_table_order) {
        const std::size_t offset = static_cast<std::size_t>(node->lba) * kSectorSize;
        std::size_t position = offset;
        {
            std::vector<std::uint8_t> dot = {0x00};
            write_record(image, position, dot, true, node->lba, node->byte_size);
            position += record_size_for(1);
            std::vector<std::uint8_t> dotdot = {0x01};
            write_record(image, position, dotdot, true, node->lba, node->byte_size);
            position += record_size_for(1);
        }
        for (const auto& child : node->children) {
            std::vector<std::uint8_t> name(child->name.begin(), child->name.end());
            if (!child->is_directory) {
                name.push_back(';');
                name.push_back('1');
            }
            write_record(image, position, name, child->is_directory, child->lba,
                         child->byte_size);
            position += record_size_for(name.size());
        }
        if (progress) progress->advance();
    }

    for (BuildNode* file : files) {
        const ByteBuffer data = ByteBuffer::read_file(file->source);
        if (data.size() != file->byte_size) throw Error("File changed while packing: " +
                                                        file->source.string());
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
