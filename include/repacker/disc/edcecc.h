#pragma once

#include <cstdint>

namespace repacker {

// Recomputes the Yellow Book EDC and ECC P/Q fields for a raw 2352-byte
// Mode 2 sector. Mode 1 and audio sectors are left untouched.
void compute_mode2_edcecc(std::uint8_t* sector);

} // namespace repacker
