#include "repacker/path_utils.h"

#include "repacker/error.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace repacker {

std::string read_text_file(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) throw Error("Cannot open file for reading: " + path.u8string());
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    if (!stream && !stream.eof()) throw Error("Failed to read file: " + path.u8string());
    return buffer.str();
}

void write_text_file(const fs::path& path, const std::string& text) {
    if (path.has_parent_path()) ensure_directory(path.parent_path());
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream) throw Error("Cannot open file for writing: " + path.u8string());
    stream.write(text.data(), static_cast<std::streamsize>(text.size()));
    stream.flush();
    if (!stream) throw Error("Failed to write file: " + path.u8string());
}

void ensure_directory(const fs::path& path) {
    std::error_code error;
    fs::create_directories(path, error);
    if (error && !fs::is_directory(path)) {
        throw Error("Cannot create directory " + path.u8string() + ": " + error.message());
    }
}

bool directory_is_empty(const fs::path& path) {
    std::error_code error;
    return fs::is_empty(path, error) && !error;
}

std::vector<fs::path> list_directory(const fs::path& path) {
    std::vector<fs::path> entries;
    std::error_code error;
    for (fs::directory_iterator it(path, error), end; it != end; it.increment(error)) {
        if (error) throw Error("Cannot list directory " + path.u8string() + ": " + error.message());
        entries.push_back(it->path());
    }
    if (error) throw Error("Cannot list directory " + path.u8string() + ": " + error.message());
    std::sort(entries.begin(), entries.end(),
              [](const fs::path& a, const fs::path& b) {
                  return a.filename().u8string() < b.filename().u8string();
              });
    return entries;
}

void remove_directory_tree(const fs::path& path) {
    std::error_code error;
    fs::remove_all(path, error);
    if (error) throw Error("Cannot remove " + path.u8string() + ": " + error.message());
}

std::uint64_t file_size(const fs::path& path) {
    std::error_code error;
    const auto size = fs::file_size(path, error);
    if (error) throw Error("Cannot stat " + path.u8string() + ": " + error.message());
    return static_cast<std::uint64_t>(size);
}

std::string to_generic_string(const fs::path& path) { return path.u8string(); }

fs::path from_generic_string(const std::string& text) { return fs::u8path(text); }

fs::path safe_join(const fs::path& root, const std::string& relative) {
    fs::path rel = from_generic_string(relative);
    if (rel.is_absolute() || rel.has_root_name() || rel.has_root_directory()) {
        throw Error("Refusing absolute path inside archive: " + relative);
    }
    for (const auto& part : rel) {
        if (part == "..") throw Error("Refusing parent traversal in archive path: " + relative);
    }
    return root / rel;
}

std::string lowercase(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string uppercase(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return text;
}

std::string trim(const std::string& text) {
    const auto begin = std::find_if_not(text.begin(), text.end(),
                                        [](unsigned char c) { return std::isspace(c) != 0; });
    const auto end = std::find_if_not(text.rbegin(), text.rend(),
                                      [](unsigned char c) { return std::isspace(c) != 0; })
                         .base();
    if (begin >= end) return {};
    return std::string(begin, end);
}

} // namespace repacker
