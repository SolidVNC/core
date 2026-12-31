// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <cstdint>
#include <span>

namespace solidvnc::rfb {

/**
 * Encrypts blocks with DES (FIPS 46-3).
 *
 * DES is not secure. It is here only because the old VNC password method
 * uses it, and because new encryption libraries do not have it.
 */
class Des {
public:
    /**
     * Prepare a key.
     * @param key  The key. DES ignores the lowest bit of each byte.
     */
    explicit Des(std::span<const std::uint8_t, 8> key);
    ~Des();

    /**
     * Encrypt one block in its memory.
     * @param block  The block.
     */
    void encrypt(std::span<std::uint8_t, 8> block) const;

private:
    std::array<std::uint64_t, 16> roundKeys_{};
};

}  // namespace solidvnc::rfb
