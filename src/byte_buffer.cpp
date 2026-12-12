#include "repacker/byte_buffer.h"

#include "repacker/error.h"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace repacker {
namespace {

[[noreturn]] void fail(const std::string& message) { throw Error(message); }

char hex_digit(unsigned value) {
    return static_cast<char>(value < 10 ? '0' + value : 'a' + (value - 10));
}

int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

} // namespace

ByteBuffer::ByteBuffer(std::string_view text)
    : data_(reinterpret_cast<const std::uint8_t*>(text.data()),
            reinterpret_cast<const std::uint8_t*>(text.data()) + text.size()) {}

ByteBuffer ByteBuffer::read_file(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    if (!stream) fail("Cannot open file for reading: " + path.string());
    const std::streamoff end = stream.tellg();
    if (end < 0) fail("Cannot determine size of file: " + path.string());
    ByteBuffer buffer;
    buffer.data_.resize(static_cast<std::size_t>(end));
    stream.seekg(0, std::ios::beg);
    if (!buffer.data_.empty()) {
        stream.read(reinterpret_cast<char*>(buffer.data_.data()),
                    static_cast<std::streamsize>(buffer.data_.size()));
        if (!stream) fail("Short read from file: " + path.string());
    }
    return buffer;
}

ByteBuffer ByteBuffer::from_string(std::string_view text) { return ByteBuffer(text); }

void ByteBuffer::write_file(const std::filesystem::path& path) const {
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream) fail("Cannot open file for writing: " + path.string());
    if (!data_.empty()) {
        stream.write(reinterpret_cast<const char*>(data_.data()),
                     static_cast<std::streamsize>(data_.size()));
    }
    stream.flush();
    if (!stream) fail("Failed to write file: " + path.string());
}

void ByteBuffer::require(std::size_t offset, std::size_t length) const {
    if (offset > data_.size() || length > data_.size() - offset) {
        std::ostringstream message;
        message << "Read out of bounds: offset 0x" << std::hex << offset << ", length 0x"
                << length << " (buffer size 0x" << data_.size() << ")";
        fail(message.str());
    }
}

std::uint8_t& ByteBuffer::operator[](std::size_t offset) {
    require(offset, 1);
    return data_[offset];
}

std::uint8_t ByteBuffer::operator[](std::size_t offset) const { return at(offset); }

std::uint8_t ByteBuffer::at(std::size_t offset) const {
    require(offset, 1);
    return data_[offset];
}

void ByteBuffer::set(std::size_t offset, std::uint8_t value) {
    require(offset, 1);
    data_[offset] = value;
}

void ByteBuffer::resize(std::size_t size, std::uint8_t fill) { data_.resize(size, fill); }

void ByteBuffer::reserve(std::size_t size) { data_.reserve(size); }

void ByteBuffer::append(const void* data, std::size_t length) {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    data_.insert(data_.end(), bytes, bytes + length);
}

void ByteBuffer::append(const ByteBuffer& other) {
    data_.insert(data_.end(), other.data_.begin(), other.data_.end());
}

void ByteBuffer::append(std::uint8_t value) { data_.push_back(value); }

std::uint8_t ByteBuffer::read_u8(std::size_t offset) const { return at(offset); }

std::uint16_t ByteBuffer::read_u16be(std::size_t offset) const {
    require(offset, 2);
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(data_[offset]) << 8) |
                                      data_[offset + 1]);
}

std::uint16_t ByteBuffer::read_u16le(std::size_t offset) const {
    require(offset, 2);
    return static_cast<std::uint16_t>(data_[offset] |
                                      (static_cast<std::uint16_t>(data_[offset + 1]) << 8));
}

std::uint32_t ByteBuffer::read_u24be(std::size_t offset) const {
    require(offset, 3);
    return (static_cast<std::uint32_t>(data_[offset]) << 16) |
           (static_cast<std::uint32_t>(data_[offset + 1]) << 8) |
           static_cast<std::uint32_t>(data_[offset + 2]);
}

std::uint32_t ByteBuffer::read_u32be(std::size_t offset) const {
    require(offset, 4);
    return (static_cast<std::uint32_t>(data_[offset]) << 24) |
           (static_cast<std::uint32_t>(data_[offset + 1]) << 16) |
           (static_cast<std::uint32_t>(data_[offset + 2]) << 8) |
           static_cast<std::uint32_t>(data_[offset + 3]);
}

std::uint32_t ByteBuffer::read_u32le(std::size_t offset) const {
    require(offset, 4);
    return static_cast<std::uint32_t>(data_[offset]) |
           (static_cast<std::uint32_t>(data_[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(data_[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(data_[offset + 3]) << 24);
}

std::uint64_t ByteBuffer::read_u64be(std::size_t offset) const {
    require(offset, 8);
    std::uint64_t value = 0;
    for (int i = 0; i < 8; ++i) {
        value = (value << 8) | data_[offset + static_cast<std::size_t>(i)];
    }
    return value;
}

std::uint64_t ByteBuffer::read_u64le(std::size_t offset) const {
    require(offset, 8);
    std::uint64_t value = 0;
    for (int i = 7; i >= 0; --i) {
        value = (value << 8) | data_[offset + static_cast<std::size_t>(i)];
    }
    return value;
}

void ByteBuffer::write_u8(std::size_t offset, std::uint8_t value) { set(offset, value); }

void ByteBuffer::write_u16be(std::size_t offset, std::uint16_t value) {
    require(offset, 2);
    data_[offset] = static_cast<std::uint8_t>(value >> 8);
    data_[offset + 1] = static_cast<std::uint8_t>(value & 0xFF);
}

void ByteBuffer::write_u16le(std::size_t offset, std::uint16_t value) {
    require(offset, 2);
    data_[offset] = static_cast<std::uint8_t>(value & 0xFF);
    data_[offset + 1] = static_cast<std::uint8_t>(value >> 8);
}

void ByteBuffer::write_u32be(std::size_t offset, std::uint32_t value) {
    require(offset, 4);
    data_[offset] = static_cast<std::uint8_t>(value >> 24);
    data_[offset + 1] = static_cast<std::uint8_t>(value >> 16);
    data_[offset + 2] = static_cast<std::uint8_t>(value >> 8);
    data_[offset + 3] = static_cast<std::uint8_t>(value);
}

void ByteBuffer::write_u32le(std::size_t offset, std::uint32_t value) {
    require(offset, 4);
    data_[offset] = static_cast<std::uint8_t>(value);
    data_[offset + 1] = static_cast<std::uint8_t>(value >> 8);
    data_[offset + 2] = static_cast<std::uint8_t>(value >> 16);
    data_[offset + 3] = static_cast<std::uint8_t>(value >> 24);
}

void ByteBuffer::write_u64be(std::size_t offset, std::uint64_t value) {
    require(offset, 8);
    for (int i = 7; i >= 0; --i) {
        data_[offset + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(value & 0xFF);
        value >>= 8;
    }
}

void ByteBuffer::write_u64le(std::size_t offset, std::uint64_t value) {
    require(offset, 8);
    for (int i = 0; i < 8; ++i) {
        data_[offset + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(value & 0xFF);
        value >>= 8;
    }
}

void ByteBuffer::copy_from(std::size_t offset, const ByteBuffer& source,
                           std::size_t source_offset, std::size_t length) {
    require(offset, length);
    source.require(source_offset, length);
    std::copy_n(source.data_.begin() + static_cast<std::ptrdiff_t>(source_offset), length,
                data_.begin() + static_cast<std::ptrdiff_t>(offset));
}

ByteBuffer ByteBuffer::slice(std::size_t offset, std::size_t length) const {
    require(offset, length);
    return ByteBuffer(Storage(data_.begin() + static_cast<std::ptrdiff_t>(offset),
                              data_.begin() + static_cast<std::ptrdiff_t>(offset + length)));
}

std::string ByteBuffer::to_string() const {
    return std::string(reinterpret_cast<const char*>(data_.data()), data_.size());
}

std::string ByteBuffer::hex(std::size_t offset, std::size_t length) const {
    require(offset, length);
    std::string result;
    result.reserve(length * 2);
    for (std::size_t i = 0; i < length; ++i) {
        const std::uint8_t byte = data_[offset + i];
        result.push_back(hex_digit(byte >> 4));
        result.push_back(hex_digit(byte & 0x0F));
    }
    return result;
}

ByteBuffer ByteBuffer::from_hex(std::string_view text) {
    if (text.size() % 2 != 0) fail("Hex string has an odd number of characters");
    ByteBuffer result;
    result.data_.reserve(text.size() / 2);
    for (std::size_t i = 0; i < text.size(); i += 2) {
        const int high = hex_value(text[i]);
        const int low = hex_value(text[i + 1]);
        if (high < 0 || low < 0) fail("Invalid character in hex string");
        result.data_.push_back(static_cast<std::uint8_t>((high << 4) | low));
    }
    return result;
}

ByteBuffer ByteBuffer::zeros(std::size_t size) { return ByteBuffer(Storage(size, 0)); }

bool ByteBuffer::starts_with(std::string_view magic) const { return starts_with(0, magic); }

bool ByteBuffer::starts_with(std::size_t offset, std::string_view magic) const {
    if (offset > data_.size() || magic.size() > data_.size() - offset) return false;
    for (std::size_t i = 0; i < magic.size(); ++i) {
        if (data_[offset + i] != static_cast<std::uint8_t>(magic[i])) return false;
    }
    return true;
}

} // namespace repacker
