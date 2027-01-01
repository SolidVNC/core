// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "old_crypto.h"

#include <bit>
#include <numeric>
#include <utility>

namespace solidvnc::rdp {
namespace {

using State = std::array<std::uint32_t, 4>;
using Block = std::array<std::uint32_t, 16>;

/**
 * Use one block with MD4.
 * @param state  The state. The function changes it.
 * @param x      The block.
 */
void md4Block(State& state, const Block& x) {
    constexpr int kShifts[3][4] = {{3, 7, 11, 19}, {3, 5, 9, 13}, {3, 9, 11, 15}};
    constexpr int kOrder[3][16] = {{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
                                   {0, 4, 8, 12, 1, 5, 9, 13, 2, 6, 10, 14, 3, 7, 11, 15},
                                   {0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15}};
    constexpr std::uint32_t kAdd[3] = {0, 0x5A827999, 0x6ED9EBA1};
    auto [a, b, c, d] = state;
    for (int round = 0; round < 3; ++round) {
        for (int i = 0; i < 16; ++i) {
            const std::uint32_t mix = round == 0   ? (b & c) | (~b & d)
                                      : round == 1 ? (b & c) | (b & d) | (c & d)
                                                   : b ^ c ^ d;
            const std::uint32_t next = std::rotl(
                a + mix + x[static_cast<std::size_t>(kOrder[round][i])] + kAdd[round],
                kShifts[round][i % 4]);
            a = std::exchange(d, std::exchange(c, std::exchange(b, next)));
        }
    }
    state = {state[0] + a, state[1] + b, state[2] + c, state[3] + d};
}

/**
 * Use one block with MD5.
 * @param state  The state. The function changes it.
 * @param x      The block.
 */
void md5Block(State& state, const Block& x) {
    constexpr int kShifts[4][4] = {{7, 12, 17, 22}, {5, 9, 14, 20}, {4, 11, 16, 23}, {6, 10, 15, 21}};
    // The values are the whole part of 2^32 * abs(sin(i + 1)).
    constexpr std::uint32_t kAdd[64] = {
        0xD76AA478, 0xE8C7B756, 0x242070DB, 0xC1BDCEEE, 0xF57C0FAF, 0x4787C62A, 0xA8304613,
        0xFD469501, 0x698098D8, 0x8B44F7AF, 0xFFFF5BB1, 0x895CD7BE, 0x6B901122, 0xFD987193,
        0xA679438E, 0x49B40821, 0xF61E2562, 0xC040B340, 0x265E5A51, 0xE9B6C7AA, 0xD62F105D,
        0x02441453, 0xD8A1E681, 0xE7D3FBC8, 0x21E1CDE6, 0xC33707D6, 0xF4D50D87, 0x455A14ED,
        0xA9E3E905, 0xFCEFA3F8, 0x676F02D9, 0x8D2A4C8A, 0xFFFA3942, 0x8771F681, 0x6D9D6122,
        0xFDE5380C, 0xA4BEEA44, 0x4BDECFA9, 0xF6BB4B60, 0xBEBFBC70, 0x289B7EC6, 0xEAA127FA,
        0xD4EF3085, 0x04881D05, 0xD9D4D039, 0xE6DB99E5, 0x1FA27CF8, 0xC4AC5665, 0xF4292244,
        0x432AFF97, 0xAB9423A7, 0xFC93A039, 0x655B59C3, 0x8F0CCC92, 0xFFEFF47D, 0x85845DD1,
        0x6FA87E4F, 0xFE2CE6E0, 0xA3014314, 0x4E0811A1, 0xF7537E82, 0xBD3AF235, 0x2AD7D2BB,
        0xEB86D391};
    constexpr int kFactor[4] = {1, 5, 3, 7};
    constexpr int kStart[4] = {0, 1, 5, 0};
    auto [a, b, c, d] = state;
    for (int i = 0; i < 64; ++i) {
        const int round = i / 16;
        const std::uint32_t mix = round == 0   ? (b & c) | (~b & d)
                                  : round == 1 ? (d & b) | (~d & c)
                                  : round == 2 ? b ^ c ^ d
                                               : c ^ (b | ~d);
        const auto word = static_cast<std::size_t>((kFactor[round] * i + kStart[round]) % 16);
        const std::uint32_t next = b + std::rotl(a + mix + x[word] + kAdd[i], kShifts[round][i % 4]);
        a = std::exchange(d, std::exchange(c, std::exchange(b, next)));
    }
    state = {state[0] + a, state[1] + b, state[2] + c, state[3] + d};
}

/**
 * Calculate a hash. MD4 and MD5 have the same padding and the same start.
 * @tparam UseBlock  The function for one block.
 * @param parts      The data.
 */
template <void (*UseBlock)(State&, const Block&)>
Hash128 hash(std::initializer_list<ByteView> parts) {
    State state{0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476};
    Block block{};
    std::uint64_t length = 0;
    const auto put = [&](std::uint8_t byte) {
        const auto position = static_cast<std::size_t>(length++ % 64);
        block[position / 4] |= std::uint32_t{byte} << (position % 4 * 8);
        if (position != 63) return;
        UseBlock(state, block);
        block.fill(0);
    };
    for (const ByteView part : parts) {
        for (const std::uint8_t byte : part) put(byte);
    }
    const std::uint64_t bits = length * 8;
    put(0x80);
    while (length % 64 != 56) put(0);
    for (int i = 0; i < 8; ++i) put(static_cast<std::uint8_t>(bits >> (8 * i)));

    Hash128 result;
    for (std::size_t i = 0; i < result.size(); ++i) {
        result[i] = static_cast<std::uint8_t>(state[i / 4] >> (i % 4 * 8));
    }
    return result;
}

}  // namespace

Hash128 md4(ByteView data) { return hash<md4Block>({data}); }

Hash128 md5(std::initializer_list<ByteView> parts) { return hash<md5Block>(parts); }

Hash128 hmacMd5(ByteView key, std::initializer_list<ByteView> parts) {
    std::array<std::uint8_t, 64> inner;
    std::array<std::uint8_t, 64> outer;
    for (std::size_t i = 0; i < inner.size(); ++i) {
        const std::uint8_t byte = i < key.size() ? key[i] : std::uint8_t{0};
        inner[i] = byte ^ 0x36;
        outer[i] = byte ^ 0x5C;
    }
    Bytes data(inner.begin(), inner.end());
    for (const ByteView part : parts) data.insert(data.end(), part.begin(), part.end());
    return md5({outer, md5({data})});
}

Rc4::Rc4(ByteView key) {
    std::iota(state_.begin(), state_.end(), std::uint8_t{0});
    std::uint8_t j = 0;
    for (std::size_t i = 0; i < state_.size(); ++i) {
        j = static_cast<std::uint8_t>(j + state_[i] + key[i % key.size()]);
        std::swap(state_[i], state_[j]);
    }
}

void Rc4::apply(std::span<std::uint8_t> data) {
    for (std::uint8_t& byte : data) {
        ++i_;
        j_ = static_cast<std::uint8_t>(j_ + state_[i_]);
        std::swap(state_[i_], state_[j_]);
        byte ^= state_[static_cast<std::uint8_t>(state_[i_] + state_[j_])];
    }
}

}  // namespace solidvnc::rdp
