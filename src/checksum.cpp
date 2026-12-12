#include "repacker/checksum.h"

namespace repacker {

std::uint32_t crc32(const void* data, std::size_t length) {
    static std::uint32_t table[256];
    static bool initialized = false;
    if (!initialized) {
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t value = i;
            for (int bit = 0; bit < 8; ++bit) {
                value = (value & 1U) ? (0xEDB88320U ^ (value >> 1)) : (value >> 1);
            }
            table[i] = value;
        }
        initialized = true;
    }

    const auto* bytes = static_cast<const std::uint8_t*>(data);
    std::uint32_t value = 0xFFFFFFFFU;
    for (std::size_t i = 0; i < length; ++i) {
        value = table[(value ^ bytes[i]) & 0xFFU] ^ (value >> 8);
    }
    return value ^ 0xFFFFFFFFU;
}

std::uint32_t crc32(const ByteBuffer& buffer) { return crc32(buffer.data(), buffer.size()); }

std::uint16_t crc16_nds(const void* data, std::size_t length) {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    std::uint16_t crc = 0xFFFFU;
    for (std::size_t i = 0; i < length; ++i) {
        crc = static_cast<std::uint16_t>(crc ^ bytes[i]);
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 1U) ? static_cast<std::uint16_t>((crc >> 1) ^ 0xA001U)
                             : static_cast<std::uint16_t>(crc >> 1);
        }
    }
    return crc;
}

std::uint16_t crc16_nds(const ByteBuffer& buffer) {
    return crc16_nds(buffer.data(), buffer.size());
}

} // namespace repacker
