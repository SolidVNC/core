// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "security.h"

#include <algorithm>

#include "des.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/text.h"

namespace solidvnc::rfb {
namespace {

/** None: the server does not ask for a password. */
class NoSecurity final : public SecurityMethod {
public:
    std::uint8_t type() const noexcept override { return 1; }
    SecurityInfo info() const override { return {"No password, no encryption", 0, false}; }
    bool alwaysHasResult() const noexcept override { return false; }
    void signIn(ByteReader&, OutputStream&, SessionListener&) override {}
};

/** VNC Authentication: a DES challenge with a password of 8 bytes. */
class VncPassword final : public SecurityMethod {
public:
    std::uint8_t type() const noexcept override { return 2; }
    SecurityInfo info() const override { return {"VNC password, no encryption", 0, true}; }

    void signIn(ByteReader& reader, OutputStream& output, SessionListener& listener) override {
        std::array<std::uint8_t, 16> challenge{};
        reader.read(challenge);
        std::optional<Credentials> credentials = listener.onCredentials({info(), false});
        if (!credentials) throw CancelledError("The user gave no password.");
        answerVncChallenge(credentials->password, challenge);
        wipe(credentials->password);
        output.write(challenge);
    }
};

/**
 * Change the sequence of the bits in a byte.
 * @param byte  The byte.
 */
std::uint8_t reverseBits(std::uint8_t byte) {
    unsigned result = 0;
    for (int bit = 0; bit < 8; ++bit) result |= (byte >> bit & 1U) << (7 - bit);
    return static_cast<std::uint8_t>(result);
}

}  // namespace

void answerVncChallenge(std::string_view password, std::span<std::uint8_t, 16> challenge) {
    std::array<std::uint8_t, 8> key{};
    for (std::size_t i = 0; i < std::min(password.size(), key.size()); ++i) {
        // VNC programs use each byte of the key with its bits reversed.
        key[i] = reverseBits(static_cast<std::uint8_t>(password[i]));
    }
    const Des des(key);
    des.encrypt(challenge.first<8>());
    des.encrypt(challenge.last<8>());
    for (volatile std::uint8_t& byte : key) byte = 0;
}

std::vector<std::unique_ptr<SecurityMethod>> makeSecurityMethods() {
    std::vector<std::unique_ptr<SecurityMethod>> list;
    list.push_back(std::make_unique<NoSecurity>());
    list.push_back(std::make_unique<VncPassword>());
    return list;
}

}  // namespace solidvnc::rfb
