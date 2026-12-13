#include "repacker/disc/romfs.h"

#include "repacker/error.h"
#include "repacker/json.h"
#include "repacker/path_utils.h"
#include "repacker/sha256.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace repacker {
namespace {

constexpr std::uint32_t kBlockSize = 0x1000;
constexpr std::uint32_t kLevel3Offset = 0x1000;
constexpr std::uint32_t kIvfcHeaderSize = 0x5C;
constexpr std::uint32_t kRomFsHeaderSize = 0x28;
constexpr std::uint32_t kDirEntrySize = 0x18;
constexpr std::uint32_t kFileEntrySize = 0x20;
constexpr std::uint32_t kEmpty = 0xFFFFFFFFU;

std::uint32_t align_up32(std::uint32_t value, std::uint32_t alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}

std::uint64_t align_up64(std::uint64_t value, std::uint64_t alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}

std::vector<std::uint8_t> utf8_to_utf16le(const std::string& text) {
    std::vector<std::uint8_t> output;
    for (std::size_t i = 0; i < text.size();) {
        std::uint32_t code = 0xFFFD;
        const unsigned char first = static_cast<unsigned char>(text[i]);
        if (first < 0x80) {
            code = first;
            ++i;
        } else if ((first & 0xE0) == 0xC0 && i + 1 < text.size()) {
            code = (first & 0x1F) << 6 | (static_cast<unsigned char>(text[i + 1]) & 0x3F);
            i += 2;
        } else if ((first & 0xF0) == 0xE0 && i + 2 < text.size()) {
            code = (first & 0x0F) << 12 |
                   (static_cast<unsigned char>(text[i + 1]) & 0x3F) << 6 |
                   (static_cast<unsigned char>(text[i + 2]) & 0x3F);
            i += 3;
        } else if ((first & 0xF8) == 0xF0 && i + 3 < text.size()) {
            code = (first & 0x07) << 18 |
                   (static_cast<unsigned char>(text[i + 1]) & 0x3F) << 12 |
                   (static_cast<unsigned char>(text[i + 2]) & 0x3F) << 6 |
                   (static_cast<unsigned char>(text[i + 3]) & 0x3F);
            i += 4;
        } else {
            ++i;
        }
        if (code < 0x10000) {
            output.push_back(static_cast<std::uint8_t>(code));
            output.push_back(static_cast<std::uint8_t>(code >> 8));
        } else {
            code -= 0x10000;
            const std::uint16_t high = static_cast<std::uint16_t>(0xD800 + (code >> 10));
            const std::uint16_t low = static_cast<std::uint16_t>(0xDC00 + (code & 0x3FF));
            output.push_back(static_cast<std::uint8_t>(high));
            output.push_back(static_cast<std::uint8_t>(high >> 8));
            output.push_back(static_cast<std::uint8_t>(low));
            output.push_back(static_cast<std::uint8_t>(low >> 8));
        }
    }
    return output;
}

std::string utf16le_to_utf8(const std::uint8_t* data, std::size_t length) {
    std::string output;
    for (std::size_t i = 0; i + 1 < length; i += 2) {
        std::uint32_t code = static_cast<std::uint32_t>(data[i]) |
                             (static_cast<std::uint32_t>(data[i + 1]) << 8);
        if (code >= 0xD800 && code <= 0xDBFF && i + 3 < length) {
            const std::uint32_t low = static_cast<std::uint32_t>(data[i + 2]) |
                                      (static_cast<std::uint32_t>(data[i + 3]) << 8);
            if (low >= 0xDC00 && low <= 0xDFFF) {
                code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                i += 2;
            }
        }
        if (code < 0x80) {
            output.push_back(static_cast<char>(code));
        } else if (code < 0x800) {
            output.push_back(static_cast<char>(0xC0 | (code >> 6)));
            output.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        } else if (code < 0x10000) {
            output.push_back(static_cast<char>(0xE0 | (code >> 12)));
            output.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
            output.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        } else {
            output.push_back(static_cast<char>(0xF0 | (code >> 18)));
            output.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
            output.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
            output.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        }
    }
    return output;
}

bool safe_component(const std::string& name) {
    return !name.empty() && name != "." && name != ".." &&
           name.find('/') == std::string::npos && name.find('\\') == std::string::npos &&
           name.find('\0') == std::string::npos;
}

struct Node {
    std::string name;
    std::vector<std::uint8_t> name16;
    fs::path source;
    std::uint64_t size = 0;
    std::vector<Node> files;
    std::vector<Node> dirs;
};

Node scan_directory(const fs::path& path, const std::string& name) {
    Node node;
    node.name = name;
    node.name16 = utf8_to_utf16le(name);
    for (const fs::path& entry : list_directory(path)) {
        const std::string child = entry.filename().u8string();
        if (fs::is_directory(entry)) {
            node.dirs.push_back(scan_directory(entry, child));
        } else if (fs::is_regular_file(entry)) {
            Node file;
            file.name = child;
            file.name16 = utf8_to_utf16le(child);
            file.source = entry;
            file.size = repacker::file_size(entry);
            node.files.push_back(std::move(file));
        }
    }
    return node;
}

std::uint32_t hash_table_count(std::uint32_t entries) {
    std::uint32_t count = entries;
    if (entries < 3) {
        count = 3;
    } else if (count < 19) {
        count |= 1;
    } else {
        while (count % 2 == 0 || count % 3 == 0 || count % 5 == 0 || count % 7 == 0 ||
               count % 11 == 0 || count % 13 == 0 || count % 17 == 0) {
            ++count;
        }
    }
    return count;
}

std::uint32_t path_hash(std::uint32_t parent, const std::vector<std::uint8_t>& name) {
    std::uint32_t hash = parent ^ 123456789U;
    for (std::size_t i = 0; i + 1 < name.size(); i += 2) {
        hash = (hash >> 5) | (hash << 27);
        hash ^= static_cast<std::uint32_t>(name[i]) |
                (static_cast<std::uint32_t>(name[i + 1]) << 8);
    }
    return hash;
}

struct Level {
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
};

class RomFsBuilder {
public:
    explicit RomFsBuilder(Node root) : root_(std::move(root)) {}

    ByteBuffer build() {
        calc(root_);
        dir_hash_count_ = hash_table_count(dir_num_);
        file_hash_count_ = hash_table_count(file_num_);
        const std::uint32_t header_size = align_up32(
            kRomFsHeaderSize + dir_hash_count_ * 4 + dir_table_len_ + file_hash_count_ * 4 +
                file_table_len_,
            0x10);

        Level level[4];
        level[3].size = header_size + data_len_;
        level[2].size = align_up64(level[3].size, kBlockSize) / kBlockSize * 0x20;
        level[1].size = align_up64(level[2].size, kBlockSize) / kBlockSize * 0x20;
        level[0].size = align_up64(level[1].size, kBlockSize) / kBlockSize * 0x20 + 0x60;
        level[3].offset = align_up64(level[0].size, kBlockSize);
        level[1].offset = level[3].offset + align_up64(level[3].size, kBlockSize);
        level[2].offset = level[1].offset + align_up64(level[1].size, kBlockSize);
        const std::uint64_t total = level[2].offset + align_up64(level[2].size, kBlockSize);

        out_ = ByteBuffer::zeros(static_cast<std::size_t>(total));
        level3_base_ = static_cast<std::uint32_t>(level[3].offset);
        out_.write_u32le(level3_base_ + 0, kRomFsHeaderSize);
        std::uint32_t cursor = kRomFsHeaderSize;
        dir_hash_offset_ = cursor;
        out_.write_u32le(level3_base_ + 4, dir_hash_offset_);
        out_.write_u32le(level3_base_ + 8, dir_hash_count_ * 4);
        cursor += dir_hash_count_ * 4;
        dir_meta_offset_ = cursor;
        out_.write_u32le(level3_base_ + 0xC, dir_meta_offset_);
        out_.write_u32le(level3_base_ + 0x10, dir_table_len_);
        cursor += dir_table_len_;
        file_hash_offset_ = cursor;
        out_.write_u32le(level3_base_ + 0x14, file_hash_offset_);
        out_.write_u32le(level3_base_ + 0x18, file_hash_count_ * 4);
        cursor += file_hash_count_ * 4;
        file_meta_offset_ = cursor;
        out_.write_u32le(level3_base_ + 0x1C, file_meta_offset_);
        out_.write_u32le(level3_base_ + 0x20, file_table_len_);
        cursor += file_table_len_;
        data_offset_ = align_up32(cursor, 0x10);
        out_.write_u32le(level3_base_ + 0x24, data_offset_);

        dir_hash_ = out_.data() + level3_base_ + dir_hash_offset_;
        file_hash_ = out_.data() + level3_base_ + file_hash_offset_;
        data_ = out_.data() + level3_base_ + data_offset_;
        for (std::uint32_t i = 0; i < dir_hash_count_; ++i) {
            std::memcpy(dir_hash_ + i * 4, "\xFF\xFF\xFF\xFF", 4);
        }
        for (std::uint32_t i = 0; i < file_hash_count_; ++i) {
            std::memcpy(file_hash_ + i * 4, "\xFF\xFF\xFF\xFF", 4);
        }

        dir_table_len_ = 0;
        file_table_len_ = 0;
        data_len_ = 0;
        add_dir(root_, 0, kEmpty);
        add_children(root_, 0);
        if (dir_table_len_ != static_cast<std::uint32_t>(out_.read_u32le(level3_base_ + 0x10)) ||
            file_table_len_ != static_cast<std::uint32_t>(out_.read_u32le(level3_base_ + 0x20))) {
            throw Error("RomFS table size calculation mismatch");
        }

        out_.write_u32le(0, 0x43465649U);
        out_.write_u32le(4, 0x10000U);
        out_.write_u32le(8, static_cast<std::uint32_t>(
                                align_up64(level[1].size, kBlockSize) / kBlockSize * 0x20));
        write_level(0x0C, 0, level[1].size);
        write_level(0x24, align_up64(level[1].size, kBlockSize), level[2].size);
        write_level(0x3C, align_up64(level[2].size, kBlockSize), level[3].size);
        out_.write_u32le(0x54, kIvfcHeaderSize);
        out_.write_u32le(0x58, 0);

        for (int i = 2; i >= 0; --i) {
            const std::uint64_t blocks = align_up64(level[i + 1].size, kBlockSize) / kBlockSize;
            for (std::uint64_t j = 0; j < blocks; ++j) {
                const std::uint8_t* block =
                    out_.data() + level[i + 1].offset + j * kBlockSize;
                const Sha256Digest digest = sha256(block, kBlockSize);
                std::uint8_t* target =
                    out_.data() + level[i].offset + (i == 0 ? 0x60 : 0) + j * 0x20;
                std::memcpy(target, digest.data(), digest.size());
            }
        }
        return std::move(out_);
    }

private:
    void calc(Node& node) {
        if (dir_table_len_ == 0) {
            dir_table_len_ = kDirEntrySize;
        } else {
            dir_table_len_ += kDirEntrySize + align_up32(static_cast<std::uint32_t>(node.name16.size()), 4);
        }
        for (const Node& file : node.files) {
            file_table_len_ += kFileEntrySize +
                               align_up32(static_cast<std::uint32_t>(file.name16.size()), 4);
            if (file.size != 0) data_len_ = align_up64(data_len_, 0x10) + file.size;
            ++file_num_;
        }
        for (Node& dir : node.dirs) {
            calc(dir);
            ++dir_num_;
        }
    }

    void write_level(std::uint32_t offset, std::uint64_t logical, std::uint64_t size) {
        out_.write_u64le(offset, logical);
        out_.write_u64le(offset + 8, size);
        out_.write_u32le(offset + 16, 12);
        out_.write_u32le(offset + 20, 0);
    }

    void add_dir(Node& node, std::uint32_t parent, std::uint32_t sibling) {
        const std::uint32_t offset = dir_table_len_;
        const std::uint32_t base = level3_base_ + dir_meta_offset_ + offset;
        const std::uint32_t name_size = static_cast<std::uint32_t>(node.name16.size());
        out_.write_u32le(base, parent);
        out_.write_u32le(base + 4, sibling);
        out_.write_u32le(base + 8, kEmpty);
        out_.write_u32le(base + 12, kEmpty);
        const std::uint32_t bucket = path_hash(parent, node.name16) % dir_hash_count_;
        const std::uint32_t head = out_.read_u32le(static_cast<std::size_t>(dir_hash_ - out_.data()) + bucket * 4);
        out_.write_u32le(base + 16, head);
        out_.write_u32le(base + 20, name_size);
        for (std::size_t i = 0; i < node.name16.size(); ++i) {
            out_.set(base + 24 + i, node.name16[i]);
        }
        out_.write_u32le(static_cast<std::size_t>(dir_hash_ - out_.data()) + bucket * 4, offset);
        dir_table_len_ += kDirEntrySize + align_up32(name_size, 4);
    }

    void add_file(Node& node, std::uint32_t parent, std::uint32_t sibling) {
        const std::uint32_t offset = file_table_len_;
        const std::uint32_t base = level3_base_ + file_meta_offset_ + offset;
        out_.write_u32le(base, parent);
        out_.write_u32le(base + 4, sibling);
        if (node.size != 0) {
            const std::uint64_t data_offset = align_up64(data_len_, 0x10);
            const ByteBuffer contents = ByteBuffer::read_file(node.source);
            if (contents.size() != node.size) throw Error("RomFS file changed while packing");
            out_.copy_from(level3_base_ + data_offset_ + data_offset, contents, 0, contents.size());
            out_.write_u64le(base + 8, data_offset);
            out_.write_u64le(base + 16, node.size);
            data_len_ = data_offset + node.size;
        } else {
            out_.write_u64le(base + 8, 0);
            out_.write_u64le(base + 16, 0);
        }
        const std::uint32_t bucket = path_hash(parent, node.name16) % file_hash_count_;
        const std::uint32_t head = out_.read_u32le(static_cast<std::size_t>(file_hash_ - out_.data()) + bucket * 4);
        out_.write_u32le(base + 24, head);
        out_.write_u32le(base + 28, static_cast<std::uint32_t>(node.name16.size()));
        for (std::size_t i = 0; i < node.name16.size(); ++i) {
            out_.set(base + 32 + i, node.name16[i]);
        }
        out_.write_u32le(static_cast<std::size_t>(file_hash_ - out_.data()) + bucket * 4, offset);
        file_table_len_ += kFileEntrySize +
                           align_up32(static_cast<std::uint32_t>(node.name16.size()), 4);
    }

    void add_children(Node& node, std::uint32_t dir_offset) {
        const std::uint32_t dir_base = level3_base_ + dir_meta_offset_ + dir_offset;
        if (!node.files.empty()) {
            out_.write_u32le(dir_base + 12, file_table_len_);
            for (std::size_t i = 0; i < node.files.size(); ++i) {
                const std::uint32_t sibling =
                    i + 1 < node.files.size()
                        ? file_table_len_ + kFileEntrySize +
                              align_up32(static_cast<std::uint32_t>(node.files[i].name16.size()), 4)
                        : kEmpty;
                add_file(node.files[i], dir_offset, sibling);
            }
        }
        if (!node.dirs.empty()) {
            out_.write_u32le(dir_base + 8, dir_table_len_);
            std::vector<std::uint32_t> offsets;
            offsets.reserve(node.dirs.size());
            for (std::size_t i = 0; i < node.dirs.size(); ++i) {
                offsets.push_back(dir_table_len_);
                const std::uint32_t sibling =
                    i + 1 < node.dirs.size()
                        ? dir_table_len_ + kDirEntrySize +
                              align_up32(static_cast<std::uint32_t>(node.dirs[i].name16.size()), 4)
                        : kEmpty;
                add_dir(node.dirs[i], dir_offset, sibling);
            }
            for (std::size_t i = 0; i < node.dirs.size(); ++i) {
                add_children(node.dirs[i], offsets[i]);
            }
        }
    }

    Node root_;
    ByteBuffer out_;
    std::uint32_t dir_table_len_ = 0;
    std::uint32_t file_table_len_ = 0;
    std::uint64_t data_len_ = 0;
    std::uint32_t file_num_ = 0;
    std::uint32_t dir_num_ = 1;
    std::uint32_t dir_hash_count_ = 0;
    std::uint32_t file_hash_count_ = 0;
    std::uint32_t level3_base_ = 0;
    std::uint32_t dir_hash_offset_ = 0;
    std::uint32_t dir_meta_offset_ = 0;
    std::uint32_t file_hash_offset_ = 0;
    std::uint32_t file_meta_offset_ = 0;
    std::uint32_t data_offset_ = 0;
    std::uint8_t* dir_hash_ = nullptr;
    std::uint8_t* file_hash_ = nullptr;
    std::uint8_t* data_ = nullptr;
};

} // namespace

bool is_romfs_image(const ByteBuffer& image) {
    return image.size() >= kLevel3Offset && image.starts_with("IVFC") &&
           image.read_u32le(4) == 0x10000U && image.read_u64le(0x44) != 0;
}

void unpack_romfs(const fs::path& image_path, const fs::path& output_dir, Progress* progress) {
    const ByteBuffer image = ByteBuffer::read_file(image_path);
    if (!is_romfs_image(image)) throw Error("Not a 3DS RomFS image");
    const std::uint64_t level3_size = image.read_u64le(0x44);
    if (level3_size < kRomFsHeaderSize || level3_size > image.size() - kLevel3Offset) {
        throw Error("RomFS level 3 size is invalid");
    }
    const ByteBuffer level3 = image.slice(kLevel3Offset, static_cast<std::size_t>(level3_size));
    const std::uint32_t dir_hash_offset = level3.read_u32le(4);
    const std::uint32_t dir_hash_size = level3.read_u32le(8);
    const std::uint32_t dir_meta_offset = level3.read_u32le(0xC);
    const std::uint32_t dir_meta_size = level3.read_u32le(0x10);
    const std::uint32_t file_hash_offset = level3.read_u32le(0x14);
    const std::uint32_t file_hash_size = level3.read_u32le(0x18);
    const std::uint32_t file_meta_offset = level3.read_u32le(0x1C);
    const std::uint32_t file_meta_size = level3.read_u32le(0x20);
    const std::uint32_t data_offset = level3.read_u32le(0x24);
    if (static_cast<std::uint64_t>(dir_hash_offset) + dir_hash_size > level3.size() ||
        static_cast<std::uint64_t>(dir_meta_offset) + dir_meta_size > level3.size() ||
        static_cast<std::uint64_t>(file_hash_offset) + file_hash_size > level3.size() ||
        static_cast<std::uint64_t>(file_meta_offset) + file_meta_size > level3.size() ||
        data_offset > level3.size()) {
        throw Error("RomFS table range is invalid");
    }

    ensure_directory(output_dir / "files");
    std::set<std::uint32_t> seen_dirs;
    std::set<std::uint32_t> seen_files;
    std::vector<std::pair<std::uint32_t, std::string>> queue;
    queue.push_back({0, ""});
    Json files = Json::array();
    std::uint32_t file_count = 0;

    while (!queue.empty()) {
        const auto task = queue.back();
        queue.pop_back();
        const std::uint32_t dir_offset = task.first;
        if (!seen_dirs.insert(dir_offset).second) throw Error("RomFS directory cycle");
        if (static_cast<std::uint64_t>(dir_offset) + kDirEntrySize > dir_meta_size) {
            throw Error("RomFS directory entry is outside the metadata table");
        }
        const std::uint32_t base = dir_meta_offset + dir_offset;
        const std::uint32_t sibling = level3.read_u32le(base + 4);
        const std::uint32_t child = level3.read_u32le(base + 8);
        std::uint32_t file = level3.read_u32le(base + 12);
        const std::uint32_t name_size = level3.read_u32le(base + 20);
        if (static_cast<std::uint64_t>(dir_offset) + kDirEntrySize + name_size > dir_meta_size) {
            throw Error("RomFS directory name is outside the metadata table");
        }
        std::string name;
        if (dir_offset != 0) {
            name = utf16le_to_utf8(level3.data() + base + kDirEntrySize, name_size);
            if (!safe_component(name)) throw Error("RomFS directory name is unsafe");
        }
        const std::string path = task.second + (name.empty() ? "" : name + "/");
        ensure_directory(safe_join(output_dir / "files", path));

        if (sibling != kEmpty) queue.push_back({sibling, task.second});
        if (child != kEmpty) queue.push_back({child, path});

        while (file != kEmpty) {
            if (!seen_files.insert(file).second) throw Error("RomFS file cycle");
            if (static_cast<std::uint64_t>(file) + kFileEntrySize > file_meta_size) {
                throw Error("RomFS file entry is outside the metadata table");
            }
            const std::uint32_t file_base = file_meta_offset + file;
            const std::uint32_t next = level3.read_u32le(file_base + 4);
            const std::uint64_t data = level3.read_u64le(file_base + 8);
            const std::uint64_t size = level3.read_u64le(file_base + 16);
            const std::uint32_t file_name_size = level3.read_u32le(file_base + 28);
            if (static_cast<std::uint64_t>(file) + kFileEntrySize + file_name_size > file_meta_size) {
                throw Error("RomFS file name is outside the metadata table");
            }
            const std::string file_name =
                utf16le_to_utf8(level3.data() + file_base + kFileEntrySize, file_name_size);
            if (!safe_component(file_name)) throw Error("RomFS file name is unsafe");
            const std::string relative = path + file_name;
            if (data_offset + data + size > level3.size()) {
                throw Error("RomFS file data is outside level 3: " + relative);
            }
            const fs::path target = safe_join(output_dir / "files", relative);
            ensure_directory(target.parent_path());
            level3.slice(data_offset + static_cast<std::size_t>(data), static_cast<std::size_t>(size))
                .write_file(target);
            Json file_json = Json::object();
            file_json.set("path", relative);
            file_json.set("size", size);
            files.push(std::move(file_json));
            ++file_count;
            file = next;
        }
    }

    Json header = Json::object();
    header.set("format", "romfs");
    header.set("console", "3DS");
    header.set("level3_offset", static_cast<std::uint64_t>(kLevel3Offset));
    header.set("level3_size", level3_size);
    header.set("file_data_offset", static_cast<std::uint64_t>(data_offset));
    header.set("files", std::move(files));
    write_text_file(output_dir / "header.json", header.dump(2) + "\n");
    if (progress) {
        progress->set_total(file_count + 1);
        for (std::uint32_t i = 0; i < file_count; ++i) progress->advance();
        progress->advance();
        progress->finish();
    }
}

void pack_romfs(const fs::path& directory, const fs::path& output, Progress* progress) {
    const fs::path files = directory / "files";
    if (!fs::is_directory(files)) throw Error("RomFS pack input is missing files/");
    Node root = scan_directory(files, "");
    RomFsBuilder builder(std::move(root));
    const ByteBuffer image = builder.build();
    image.write_file(output);
    if (progress) {
        progress->set_total(1);
        progress->advance();
        progress->finish();
    }
}

} // namespace repacker
