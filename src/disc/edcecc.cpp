#include "repacker/disc/edcecc.h"

#include <array>
#include <cstdint>

namespace repacker {
namespace {

// EDC/ECC implementation follows the Yellow Book algorithm as documented by
// the MIT-licensed pcsx-redux/iec-60908b reference implementation.
struct Tables {
    std::array<std::uint32_t, 256> crc{};
    std::array<std::uint8_t, 512> exp{};
    std::array<std::uint8_t, 256> log{};
    std::array<std::uint8_t, 256> mul2{};
    std::array<std::uint8_t, 256> div3{};
};

std::uint32_t reverse32(std::uint32_t value) {
    value = ((value >> 1) & 0x55555555U) | ((value & 0x55555555U) << 1);
    value = ((value >> 2) & 0x33333333U) | ((value & 0x33333333U) << 2);
    value = ((value >> 4) & 0x0F0F0F0FU) | ((value & 0x0F0F0F0FU) << 4);
    value = ((value >> 8) & 0x00FF00FFU) | ((value & 0x00FF00FFU) << 8);
    return (value >> 16) | (value << 16);
}

Tables make_tables() {
    Tables tables;
    const std::uint32_t polynomial = reverse32(0x8001801BU);
    for (std::uint32_t d = 0; d < 256; ++d) {
        std::uint32_t r = d;
        for (int bit = 0; bit < 8; ++bit) {
            r = (r & 1U) ? (r >> 1) ^ polynomial : r >> 1;
        }
        tables.crc[d] = r;
    }

    std::uint8_t x = 1;
    for (int i = 0; i < 255; ++i) {
        tables.exp[i] = x;
        tables.log[x] = static_cast<std::uint8_t>(i);
        x = static_cast<std::uint8_t>((x << 1) ^ ((x & 0x80) ? 0x1D : 0));
    }
    for (int i = 255; i < 512; ++i) tables.exp[i] = tables.exp[i - 255];

    for (int i = 0; i < 256; ++i) {
        tables.mul2[i] = static_cast<std::uint8_t>((i << 1) ^ ((i & 0x80) ? 0x1D : 0));
        tables.div3[i] = i == 0
                             ? 0
                             : tables.exp[(tables.log[i] + 255 - tables.log[3]) % 255];
    }
    return tables;
}

const Tables& tables() {
    static const Tables value = make_tables();
    return value;
}

} // namespace

void compute_mode2_edcecc(std::uint8_t* sector) {
    const Tables& t = tables();
    std::uint8_t* location = sector + 12;
    std::uint8_t* cursor = location + 3;
    const std::uint8_t mode = *cursor++;
    if (mode != 2) return;

    std::uint8_t* subheader = cursor;
    const bool form2 = (subheader[2] & 0x20) != 0;
    const unsigned length = (form2 ? 2324U : 2048U) + 8U;

    std::uint32_t edc = 0;
    for (unsigned i = 0; i < length; ++i) {
        edc = t.crc[(edc ^ subheader[i]) & 0xFFU] ^ (edc >> 8);
    }
    std::uint8_t* edc_ptr = subheader + length;
    *edc_ptr++ = static_cast<std::uint8_t>(edc);
    *edc_ptr++ = static_cast<std::uint8_t>(edc >> 8);
    *edc_ptr++ = static_cast<std::uint8_t>(edc >> 16);
    *edc_ptr++ = static_cast<std::uint8_t>(edc >> 24);
    if (form2) return;

    std::uint8_t* ecc_data = location;
    const std::uint8_t actual_location[3] = {location[0], location[1], location[2]};
    location[0] = location[1] = location[2] = location[3] = 0;

    for (unsigned i = 0; i < 86; ++i) {
        std::uint16_t ecc = 0;
        for (unsigned j = 0; j < 24; ++j) {
            const std::uint8_t coeff = ecc_data[86 * j + i];
            ecc = t.mul2[(ecc & 0xFFU) ^ coeff] |
                  ((ecc & 0xFF00U) ^ (static_cast<std::uint16_t>(coeff) << 8));
        }
        std::uint8_t high = static_cast<std::uint8_t>(ecc >> 8);
        const std::uint8_t low = t.div3[t.mul2[ecc & 0xFFU] ^ high];
        high ^= low;
        ecc = static_cast<std::uint16_t>(low | (high << 8));
        ecc_data[24 * 86 + i] = static_cast<std::uint8_t>(ecc);
        ecc_data[25 * 86 + i] = static_cast<std::uint8_t>(ecc >> 8);
    }

    for (unsigned i = 0; i < 52; ++i) {
        std::uint16_t ecc = 0;
        for (unsigned j = 0; j < 43; ++j) {
            const unsigned index = ((44 * j + 43 * (i / 2)) % 1118) * 2 + (i & 1);
            const std::uint8_t coeff = ecc_data[index];
            ecc = t.mul2[(ecc & 0xFFU) ^ coeff] |
                  ((ecc & 0xFF00U) ^ (static_cast<std::uint16_t>(coeff) << 8));
        }
        std::uint8_t high = static_cast<std::uint8_t>(ecc >> 8);
        const std::uint8_t low = t.div3[t.mul2[ecc & 0xFFU] ^ high];
        high ^= low;
        ecc = static_cast<std::uint16_t>(low | (high << 8));
        ecc_data[43 * 26 * 2 + i] = static_cast<std::uint8_t>(ecc);
        ecc_data[44 * 26 * 2 + i] = static_cast<std::uint8_t>(ecc >> 8);
    }

    location[0] = actual_location[0];
    location[1] = actual_location[1];
    location[2] = actual_location[2];
    location[3] = 2;
}

} // namespace repacker
