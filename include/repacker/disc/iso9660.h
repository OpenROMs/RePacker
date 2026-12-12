#pragma once

#include "repacker/byte_buffer.h"
#include "repacker/log.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace repacker {

struct IsoEntry {
    std::string path; // forward-slash path relative to the disc root
    bool is_directory = false;
    std::uint32_t extent = 0;
    std::uint32_t size = 0;
};

// Read-only ISO9660 parser (primary volume descriptor, no Rock Ridge/Joliet).
class Iso9660Image {
public:
    static bool looks_like(const ByteBuffer& image);

    void parse(const ByteBuffer& image);

    const std::vector<IsoEntry>& entries() const noexcept { return entries_; }
    const IsoEntry* find(const std::string& path) const;
    ByteBuffer extract(const IsoEntry& entry) const;
    ByteBuffer extract(const std::string& path) const;

    std::uint32_t sector_size() const noexcept { return sector_size_; }
    std::uint32_t volume_space_size() const noexcept { return volume_space_size_; }
    std::string system_id() const { return system_id_; }
    std::string volume_id() const { return volume_id_; }
    std::string publisher() const { return publisher_; }
    std::string application_id() const { return application_id_; }
    const ByteBuffer& image() const noexcept { return image_; }

private:
    void parse_directory(std::uint32_t extent, std::uint32_t size, const std::string& prefix,
                         int depth);

    ByteBuffer image_;
    std::uint32_t sector_size_ = 2048;
    std::uint32_t volume_space_size_ = 0;
    std::uint32_t root_extent_ = 0;
    std::uint32_t root_size_ = 0;
    std::string system_id_;
    std::string volume_id_;
    std::string publisher_;
    std::string application_id_;
    std::vector<IsoEntry> entries_;
    std::vector<std::uint32_t> visited_extents_;
};

void unpack_iso9660(const std::filesystem::path& image, const std::filesystem::path& output_dir,
                    Progress* progress = nullptr);

void pack_iso9660(const std::filesystem::path& directory, const std::filesystem::path& output,
                  Progress* progress = nullptr);

} // namespace repacker
