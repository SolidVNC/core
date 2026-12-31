// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "des.h"

namespace solidvnc::rfb {
namespace {

// The tables of FIPS 46-3. Bit 1 is the highest bit.
constexpr std::uint8_t kInitial[] = {
    58, 50, 42, 34, 26, 18, 10, 2, 60, 52, 44, 36, 28, 20, 12, 4, 62, 54, 46, 38, 30, 22,
    14, 6,  64, 56, 48, 40, 32, 24, 16, 8, 57, 49, 41, 33, 25, 17, 9, 1,  59, 51, 43, 35,
    27, 19, 11, 3,  61, 53, 45, 37, 29, 21, 13, 5, 63, 55, 47, 39, 31, 23, 15, 7};
constexpr std::uint8_t kFinal[] = {
    40, 8,  48, 16, 56, 24, 64, 32, 39, 7,  47, 15, 55, 23, 63, 31, 38, 6,  46, 14, 54, 22,
    62, 30, 37, 5,  45, 13, 53, 21, 61, 29, 36, 4,  44, 12, 52, 20, 60, 28, 35, 3,  43, 11,
    51, 19, 59, 27, 34, 2,  42, 10, 50, 18, 58, 26, 33, 1,  41, 9,  49, 17, 57, 25};
constexpr std::uint8_t kExpand[] = {
    32, 1,  2,  3,  4,  5,  4,  5,  6,  7,  8,  9,  8,  9,  10, 11, 12, 13, 12, 13, 14, 15, 16, 17,
    16, 17, 18, 19, 20, 21, 20, 21, 22, 23, 24, 25, 24, 25, 26, 27, 28, 29, 28, 29, 30, 31, 32, 1};
constexpr std::uint8_t kMix[] = {16, 7, 20, 21, 29, 12, 28, 17, 1,  15, 23, 26, 5,  18, 31, 10,
                                 2,  8, 24, 14, 32, 27, 3,  9,  19, 13, 30, 6,  22, 11, 4,  25};
constexpr std::uint8_t kKeyFirst[] = {
    57, 49, 41, 33, 25, 17, 9,  1,  58, 50, 42, 34, 26, 18, 10, 2,  59, 51, 43, 35, 27, 19, 11, 3,
    60, 52, 44, 36, 63, 55, 47, 39, 31, 23, 15, 7,  62, 54, 46, 38, 30, 22, 14, 6,  61, 53, 45, 37,
    29, 21, 13, 5,  28, 20, 12, 4};
constexpr std::uint8_t kKeySecond[] = {
    14, 17, 11, 24, 1,  5,  3,  28, 15, 6,  21, 10, 23, 19, 12, 4,  26, 8,  16, 7,  27, 20, 13, 2,
    41, 52, 31, 37, 47, 55, 30, 40, 51, 45, 33, 48, 44, 49, 39, 56, 34, 53, 46, 42, 50, 36, 29, 32};
constexpr std::uint8_t kKeyShifts[] = {1, 1, 2, 2, 2, 2, 2, 2, 1, 2, 2, 2, 2, 2, 2, 1};
constexpr std::uint8_t kBoxes[8][64] = {
    {14, 4,  13, 1, 2,  15, 11, 8,  3,  10, 6,  12, 5,  9,  0, 7, 0,  15, 7,  4,  14, 2,
     13, 1,  10, 6, 12, 11, 9,  5,  3,  8,  4,  1,  14, 8,  13, 6, 2,  11, 15, 12, 9,  7,
     3,  10, 5,  0, 15, 12, 8,  2,  4,  9,  1,  7,  5,  11, 3, 14, 10, 0,  6,  13},
    {15, 1,  8,  14, 6,  11, 3, 4,  9,  7, 2,  13, 12, 0,  5, 10, 3, 13, 4,  7, 15, 2,
     8,  14, 12, 0,  1,  10, 6, 9,  11, 5, 0,  14, 7,  11, 10, 4, 13, 1,  5, 8, 12, 6,
     9,  3,  2,  15, 13, 8,  10, 1, 3,  15, 4, 2,  11, 6,  7, 12, 0,  5,  14, 9},
    {10, 0,  9,  14, 6, 3,  15, 5,  1,  13, 12, 7,  11, 4,  2, 8, 13, 7,  0,  9, 3,  4,
     6,  10, 2,  8,  5, 14, 12, 11, 15, 1,  13, 6,  4,  9,  8, 15, 3, 0,  11, 1, 2,  12,
     5,  10, 14, 7,  1, 10, 13, 0,  6,  9,  8,  7,  4,  15, 14, 3, 11, 5, 2,  12},
    {7,  13, 14, 3, 0,  6,  9, 10, 1,  2,  8,  5, 11, 12, 4,  15, 13, 8, 11, 5,  6,  15,
     0,  3,  4,  7, 2,  12, 1, 10, 14, 9,  10, 6, 9,  0,  12, 11, 7, 13, 15, 1,  3,  14,
     5,  2,  8,  4, 3,  15, 0, 6,  10, 1,  13, 8, 9,  4,  5,  11, 12, 7, 2,  14},
    {2,  12, 4,  1,  7,  10, 11, 6, 8,  5,  3,  15, 13, 0,  14, 9,  14, 11, 2,  12, 4,  7,
     13, 1,  5,  0,  15, 10, 3,  9, 8,  6,  4,  2,  1,  11, 10, 13, 7,  8,  15, 9,  12, 5,
     6,  3,  0,  14, 11, 8,  12, 7, 1,  14, 2,  13, 6,  15, 0,  9,  10, 4,  5,  3},
    {12, 1,  10, 15, 9,  2,  6, 8,  0,  13, 3,  4,  14, 7, 5,  11, 10, 15, 4,  2, 7,  12,
     9,  5,  6,  1,  13, 14, 0, 11, 3,  8,  9,  14, 15, 5, 2,  8,  12, 3,  7,  0, 4,  10,
     1,  13, 11, 6,  4,  3,  2, 12, 9,  5,  15, 10, 11, 14, 1, 7,  6,  0,  8,  13},
    {4,  11, 2,  14, 15, 0,  8,  13, 3, 12, 9,  7,  5,  10, 6, 1,  13, 0,  11, 7,  4,  9,
     1,  10, 14, 3,  5,  12, 2,  15, 8, 6,  1,  4,  11, 13, 12, 3, 7,  14, 10, 15, 6,  8,
     0,  5,  9,  2,  6,  11, 13, 8,  1, 4,  10, 7,  9,  5,  0, 15, 14, 2,  3,  12},
    {13, 2,  8, 4,  6, 15, 11, 1, 10, 9,  3,  14, 5, 0,  12, 7,  1,  15, 13, 8, 10, 3,
     7,  4,  12, 5, 6, 11, 0,  14, 9, 2,  7,  11, 4, 1,  9,  12, 14, 2,  0,  6, 10, 13,
     15, 3,  5, 8,  2, 1,  14, 7, 4,  10, 8,  13, 15, 12, 9, 0,  3,  5,  6,  11}};

/**
 * Move the bits of a value.
 * @param value  The value.
 * @param width  The number of bits in the value.
 * @param table  For each output bit, the number of the input bit.
 */
template <std::size_t N>
std::uint64_t permute(std::uint64_t value, int width, const std::uint8_t (&table)[N]) {
    std::uint64_t result = 0;
    for (const std::uint8_t bit : table) result = result << 1 | (value >> (width - bit) & 1);
    return result;
}

/**
 * Join eight bytes to one big-endian value.
 * @param bytes  The bytes.
 */
std::uint64_t load(std::span<const std::uint8_t, 8> bytes) {
    std::uint64_t value = 0;
    for (const std::uint8_t byte : bytes) value = value << 8 | byte;
    return value;
}

/**
 * Do the DES function on one half of a block.
 * @param half  The 32-bit half.
 * @param key   The 48-bit round key.
 */
std::uint32_t scramble(std::uint32_t half, std::uint64_t key) {
    const std::uint64_t mixed = permute(half, 32, kExpand) ^ key;
    std::uint32_t result = 0;
    for (int box = 0; box < 8; ++box) {
        const auto six = static_cast<unsigned>(mixed >> (42 - 6 * box) & 63);
        // The outer bits select the row, and the inner bits select the column.
        const unsigned index = (six & 0x20) | (six & 1) << 4 | (six >> 1 & 15);
        result = result << 4 | kBoxes[box][index];
    }
    return static_cast<std::uint32_t>(permute(result, 32, kMix));
}

}  // namespace

Des::Des(std::span<const std::uint8_t, 8> key) {
    constexpr std::uint64_t kHalf = (1U << 28) - 1;
    const std::uint64_t start = permute(load(key), 64, kKeyFirst);
    std::uint64_t left = start >> 28;
    std::uint64_t right = start & kHalf;
    for (std::size_t round = 0; round < roundKeys_.size(); ++round) {
        const int shift = kKeyShifts[round];
        left = (left << shift | left >> (28 - shift)) & kHalf;
        right = (right << shift | right >> (28 - shift)) & kHalf;
        roundKeys_[round] = permute(left << 28 | right, 56, kKeySecond);
    }
}

Des::~Des() {
    // The compiler cannot remove writes through a volatile pointer.
    for (volatile std::uint64_t& key : roundKeys_) key = 0;
}

void Des::encrypt(std::span<std::uint8_t, 8> block) const {
    const std::uint64_t mixed = permute(load(block), 64, kInitial);
    auto left = static_cast<std::uint32_t>(mixed >> 32);
    auto right = static_cast<std::uint32_t>(mixed);
    for (const std::uint64_t key : roundKeys_) {
        const std::uint32_t next = left ^ scramble(right, key);
        left = right;
        right = next;
    }
    std::uint64_t result = permute(std::uint64_t{right} << 32 | left, 64, kFinal);
    for (std::size_t i = block.size(); i-- > 0; result >>= 8) {
        block[i] = static_cast<std::uint8_t>(result);
    }
}

}  // namespace solidvnc::rfb
