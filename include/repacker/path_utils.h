#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace repacker {

namespace fs = std::filesystem;

std::string read_text_file(const fs::path& path);
void write_text_file(const fs::path& path, const std::string& text);

void ensure_directory(const fs::path& path);
bool directory_is_empty(const fs::path& path);
std::vector<fs::path> list_directory(const fs::path& path);
void remove_directory_tree(const fs::path& path);

std::uint64_t file_size(const fs::path& path);

// Converts a filesystem path to a forward-slash path suitable for JSON and
// cross-platform comparisons.
std::string to_generic_string(const fs::path& path);
fs::path from_generic_string(const std::string& text);

// Joins a relative archive path onto a root directory, rejecting absolute
// paths and any ".." component (zip-slip style traversal).
fs::path safe_join(const fs::path& root, const std::string& relative);

std::string lowercase(std::string text);
std::string uppercase(std::string text);
std::string trim(const std::string& text);

} // namespace repacker
