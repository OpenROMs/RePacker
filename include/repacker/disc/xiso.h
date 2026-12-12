#pragma once

#include "repacker/byte_buffer.h"
#include "repacker/log.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace repacker {

struct XisoEntry {
    std::string path;
    bool is_directory = false;
    std::uint32_t sector = 0;
    std::uint32_t size = 0;
};

// Reader for Xbox XDVDFS ("XISO") images.
class XisoImage {
public:
    static bool looks_like(const ByteBuffer& image);

    void parse(const ByteBuffer& image);

    const std::vector<XisoEntry>& entries() const noexcept { return entries_; }
    const XisoEntry* find(const std::string& path) const;
    ByteBuffer extract(const XisoEntry& entry) const;
    ByteBuffer extract(const std::string& path) const;

    std::uint32_t root_sector() const noexcept { return root_sector_; }
    std::uint32_t root_size() const noexcept { return root_size_; }
    const ByteBuffer& image() const noexcept { return image_; }

private:
    void parse_directory(std::uint32_t sector, std::uint32_t size, const std::string& prefix,
                         int depth);

    ByteBuffer image_;
    std::uint32_t root_sector_ = 0;
    std::uint32_t root_size_ = 0;
    std::vector<XisoEntry> entries_;
    std::vector<std::uint32_t> visited_directories_;
};

void unpack_xiso(const std::filesystem::path& image, const std::filesystem::path& output_dir,
                 Progress* progress = nullptr);

void pack_xiso(const std::filesystem::path& directory, const std::filesystem::path& output,
               Progress* progress = nullptr);

} // namespace repacker
