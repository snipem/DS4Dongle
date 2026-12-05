//
// CRC-32 helpers for DS4 Bluetooth reports. Pure C++ (no SDK dependency) so the
// host unit tests (tests/) can verify them.
//
// A DS4 BT report's trailing CRC-32 (standard reflected polynomial 0xEDB88320)
// covers the 1-byte HIDP transaction header *plus* the report. The header is
// not part of the buffer we hand around, so it is folded into a precomputed
// seed: seed == crc32_standard({header}).
//   0xA2 (DATA | OUTPUT)  -> output reports 0x11 / 0x17 we send
//   0x53 (SET_REPORT | FEATURE) -> feature reports we write to the controller
//

#ifndef DS4_BRIDGE_CRC32_H
#define DS4_BRIDGE_CRC32_H

#include <array>
#include <cstddef>
#include <cstdint>

// Keep the lookup table in RAM on the device (it is used on the per-report hot
// path); on the host there is no such section.
#if defined(__has_include)
#  if __has_include("pico/platform/sections.h")
#    include "pico/platform/sections.h"
#    define DS4_CRC_TABLE_SECTION __not_in_flash("crc32_lookup_table")
#  endif
#endif
#ifndef DS4_CRC_TABLE_SECTION
#  define DS4_CRC_TABLE_SECTION
#endif

inline constexpr uint32_t crc32_table_entry(uint32_t index) {
    for (unsigned bit = 0; bit < 8; ++bit) {
        index = (index >> 1) ^ (0xEDB88320 & -(index & 1));
    }
    return index;
}

inline constexpr auto make_crc32_table() {
    std::array<uint32_t, 256> table{};
    for (uint32_t i = 0; i < table.size(); ++i) {
        table[i] = crc32_table_entry(i);
    }
    return table;
}

inline constexpr std::array<uint32_t, 256> DS4_CRC_TABLE_SECTION
crc32_lookup_table = make_crc32_table();

// `seed` is the CRC of the bytes that logically precede `data` (0 = none).
inline uint32_t crc32_seeded(const uint8_t *data, size_t size, const uint32_t seed) {
    uint32_t crc = ~seed;

    while (size--) {
        crc = (crc >> 8) ^ crc32_lookup_table[(crc ^ *data++) & 0xff];
    }

    return ~crc;
}

constexpr uint32_t DS4_CRC_SEED_OUTPUT = 0xEADA2D49;  // crc32({0xA2})
constexpr uint32_t DS4_CRC_SEED_SET_FEATURE = 0x2060EFC3;  // crc32({0x53})

inline uint32_t crc32(const uint8_t* data, size_t size) {
    return crc32_seeded(data, size, DS4_CRC_SEED_OUTPUT);
}

inline void fill_output_report_checksum(uint8_t* outputData,size_t len)
{
    uint32_t crc = crc32(outputData, len - 4);
    outputData[len - 4] = (crc >> 0) & 0xFF;
    outputData[len - 3] = (crc >> 8) & 0xFF;
    outputData[len - 2] = (crc >> 16) & 0xFF;
    outputData[len - 1] = (crc >> 24) & 0xFF;
}

inline uint32_t crc32_feature(const uint8_t *data, std::size_t size) {
    // https://github.com/rafaelvaloto/Dualsense-Multiplatform/blob/main/Source/Private/GCore/Utils/CR32.cpp
    return crc32_seeded(data, size, DS4_CRC_SEED_SET_FEATURE);
}

inline void fill_feature_report_checksum(uint8_t *data, const size_t len) {
    uint32_t crc = crc32_feature(data,len - 4);
    data[len - 4] = (crc >> 0) & 0xFF;
    data[len - 3] = (crc >> 8) & 0xFF;
    data[len - 2] = (crc >> 16) & 0xFF;
    data[len - 1] = (crc >> 24) & 0xFF;
}

#endif // DS4_BRIDGE_CRC32_H
