#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace repacker {

using Sha256Digest = std::array<std::uint8_t, 32>;

Sha256Digest sha256(const void* data, std::size_t length);

} // namespace repacker
