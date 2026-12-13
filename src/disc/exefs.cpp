#include "repacker/disc/exefs.h"

#include "repacker/error.h"
#include "repacker/json.h"
#include "repacker/path_utils.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace repacker {
namespace {

constexpr std::uint32_t kHeaderSize = 0x200;
constexpr std::uint32_t kEntryCount = 10;
constexpr std::uint32_t kEntrySize = 16;

std::string entry_name(const ByteBuffer& image, std::size_t offset) {
    std::string name;
    for (std::size_t i = 0; i < 8; ++i) {
        const char c = static_cast<char>(image.at(offset + i));
        if (c == '\0') break;
        name.push_back(c);
    }
    return name;
}

std::string file_name_for_entry(const std::string& name) {
    if (name == ".code") return "code.bin";
    if (name == "banner") return "banner.bin";
    if (name == "icon") return "icon.bin";
    if (name == "logo") return "logo.bin";
    if (name == "sound") return "sound.bin";
    std::string result;
    for (char c : name) {
        if (c == '.') continue;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-') {
            result.push_back(c);
        } else {
            result.push_back('_');
        }
    }
    if (result.empty()) result = "entry";
    return result + ".bin";
}


} // namespace

bool is_exefs_image(const ByteBuffer& image) {
    if (image.size() < kHeaderSize) return false;
    const std::string name = entry_name(image, 0);
    if (name.empty()) return false;
    const std::uint32_t offset = image.read_u32le(8);
    const std::uint32_t size = image.read_u32le(12);
    return offset >= kHeaderSize && static_cast<std::uint64_t>(offset) + size <= image.size();
}

void unpack_exefs(const fs::path& image_path, const fs::path& output_dir, Progress* progress) {
    const ByteBuffer image = ByteBuffer::read_file(image_path);
    if (!is_exefs_image(image)) throw Error("Not an ExeFS image");

    ensure_directory(output_dir / "files");
    Json entries = Json::array();
    std::uint32_t count = 0;
    for (std::uint32_t i = 0; i < kEntryCount; ++i) {
        const std::size_t base = static_cast<std::size_t>(i) * kEntrySize;
        const std::string name = entry_name(image, base);
        if (name.empty()) continue;
        const std::uint32_t offset = image.read_u32le(base + 8);
        const std::uint32_t size = image.read_u32le(base + 12);
        if (offset < kHeaderSize || static_cast<std::uint64_t>(offset) + size > image.size()) {
            throw Error("ExeFS entry is outside the image: " + name);
        }
        const std::string file = file_name_for_entry(name);
        const fs::path target = safe_join(output_dir / "files", file);
        image.slice(offset, size).write_file(target);
        Json entry = Json::object();
        entry.set("name", name);
        entry.set("offset", static_cast<std::uint64_t>(offset));
        entry.set("size", static_cast<std::uint64_t>(size));
        entry.set("file", "files/" + file);
        entries.push(std::move(entry));
        ++count;
    }
    if (count == 0) throw Error("ExeFS image has no entries");

    Json header = Json::object();
    header.set("format", "exefs");
    header.set("console", "3DS");
    header.set("header_size", static_cast<std::uint64_t>(kHeaderSize));
    header.set("entries", std::move(entries));
    write_text_file(output_dir / "header.json", header.dump(2) + "\n");
    if (progress) {
        progress->set_total(count);
        for (std::uint32_t i = 0; i < count; ++i) progress->advance();
        progress->finish();
    }
}

void pack_exefs(const fs::path& directory, const fs::path& output, Progress* progress) {
    const fs::path header_path = directory / "header.json";
    if (!fs::exists(header_path)) throw Error("ExeFS pack input is missing header.json");
    const Json header = Json::parse(read_text_file(header_path));
    if (header.get_string("format") != "exefs") throw Error("header.json is not an ExeFS manifest");
    const Json* entries = header.find("entries");
    if (entries == nullptr || !entries->is_array() || entries->as_array().empty()) {
        throw Error("ExeFS header.json has no entries");
    }
    if (entries->as_array().size() > kEntryCount) {
        throw Error("ExeFS supports at most 10 entries");
    }

    std::vector<std::pair<std::string, ByteBuffer>> files;
    std::uint32_t cursor = kHeaderSize;
    for (const Json& entry : entries->as_array()) {
        const std::string name = entry.get_string("name");
        const std::string file = entry.get_string("file");
        if (name.empty() || name.size() > 8) throw Error("ExeFS entry name is invalid");
        if (file.empty()) throw Error("ExeFS entry has no file path");
        const fs::path source = safe_join(directory, file);
        ByteBuffer contents = ByteBuffer::read_file(source);
        cursor = (cursor + 0x1FF) & ~0x1FFU;
        files.emplace_back(name, std::move(contents));
        cursor += static_cast<std::uint32_t>(files.back().second.size());
    }

    ByteBuffer image = ByteBuffer::zeros(cursor);
    cursor = kHeaderSize;
    for (std::size_t i = 0; i < files.size(); ++i) {
        const std::string& name = files[i].first;
        const ByteBuffer& contents = files[i].second;
        cursor = (cursor + 0x1FF) & ~0x1FFU;
        const std::size_t base = i * kEntrySize;
        for (std::size_t j = 0; j < name.size(); ++j) {
            image.set(base + j, static_cast<std::uint8_t>(name[j]));
        }
        image.write_u32le(base + 8, cursor);
        image.write_u32le(base + 12, static_cast<std::uint32_t>(contents.size()));
        image.copy_from(cursor, contents, 0, contents.size());
        cursor += static_cast<std::uint32_t>(contents.size());
    }

    image.write_file(output);
    if (progress) {
        progress->set_total(1);
        progress->advance();
        progress->finish();
    }
}

} // namespace repacker
