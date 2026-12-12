#pragma once

#include "repacker/byte_buffer.h"

#include <cstdint>

namespace repacker {

std::uint32_t crc32(const void* data, std::size_t length);
std::uint32_t crc32(const ByteBuffer& buffer);

// CRC-16 used by the Nintendo DS header, logo and secure-area checksums:
// reflected polynomial 0xA001, initial value 0xFFFF, no final inversion.
std::uint16_t crc16_nds(const void* data, std::size_t length);
std::uint16_t crc16_nds(const ByteBuffer& buffer);

} // namespace repacker
