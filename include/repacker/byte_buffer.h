#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace repacker {

// A bounds-checked byte container used by every parser/writer in RePacker.
// Out-of-range reads throw repacker::Error instead of returning garbage.
class ByteBuffer {
public:
    using Storage = std::vector<std::uint8_t>;

    ByteBuffer() = default;
    explicit ByteBuffer(Storage bytes) : data_(std::move(bytes)) {}
    explicit ByteBuffer(std::string_view text);

    static ByteBuffer read_file(const std::filesystem::path& path);
    static ByteBuffer from_string(std::string_view text);

    void write_file(const std::filesystem::path& path) const;

    std::size_t size() const noexcept { return data_.size(); }
    bool empty() const noexcept { return data_.empty(); }
    std::uint8_t* data() noexcept { return data_.data(); }
    const std::uint8_t* data() const noexcept { return data_.data(); }

    std::uint8_t& operator[](std::size_t offset);
    std::uint8_t operator[](std::size_t offset) const;

    std::uint8_t at(std::size_t offset) const;
    void set(std::size_t offset, std::uint8_t value);

    void resize(std::size_t size, std::uint8_t fill = 0);
    void reserve(std::size_t size);
    void append(const void* data, std::size_t length);
    void append(const ByteBuffer& other);
    void append(std::uint8_t value);

    std::uint8_t read_u8(std::size_t offset) const;
    std::uint16_t read_u16be(std::size_t offset) const;
    std::uint16_t read_u16le(std::size_t offset) const;
    std::uint32_t read_u24be(std::size_t offset) const;
    std::uint32_t read_u32be(std::size_t offset) const;
    std::uint32_t read_u32le(std::size_t offset) const;
    std::uint64_t read_u64be(std::size_t offset) const;
    std::uint64_t read_u64le(std::size_t offset) const;

    void write_u8(std::size_t offset, std::uint8_t value);
    void write_u16be(std::size_t offset, std::uint16_t value);
    void write_u16le(std::size_t offset, std::uint16_t value);
    void write_u32be(std::size_t offset, std::uint32_t value);
    void write_u32le(std::size_t offset, std::uint32_t value);
    void write_u64be(std::size_t offset, std::uint64_t value);
    void write_u64le(std::size_t offset, std::uint64_t value);

    void copy_from(std::size_t offset, const ByteBuffer& source, std::size_t source_offset,
                   std::size_t length);

    ByteBuffer slice(std::size_t offset, std::size_t length) const;
    Storage to_vector() const { return data_; }
    const Storage& storage() const noexcept { return data_; }
    std::string to_string() const;
    std::string hex(std::size_t offset, std::size_t length) const;

    static ByteBuffer from_hex(std::string_view hex);
    static ByteBuffer zeros(std::size_t size);

    bool starts_with(std::string_view magic) const;
    bool starts_with(std::size_t offset, std::string_view magic) const;

private:
    void require(std::size_t offset, std::size_t length) const;

    Storage data_;
};

} // namespace repacker
