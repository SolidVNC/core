// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

#include "solidvnc/base/byte_reader.h"
#include "solidvnc/base/session.h"
#include "solidvnc/base/stream.h"

namespace solidvnc::rfb {

/** One method to sign in to a VNC server. */
class SecurityMethod {
public:
    virtual ~SecurityMethod() = default;

    /** Get the number of the method in the public list. */
    virtual std::uint8_t type() const noexcept = 0;

    /** Get the protection that the method gives. */
    virtual SecurityInfo info() const = 0;

    /** Tell if servers before version 3.8 send a result for this method. */
    virtual bool alwaysHasResult() const noexcept { return true; }

    /**
     * Do the messages of the method, up to the SecurityResult message.
     * @param reader    The data from the server.
     * @param output    The data to the server.
     * @param listener  Supplies the credentials.
     */
    virtual void signIn(ByteReader& reader, OutputStream& output, SessionListener& listener) = 0;
};

/** Make the methods that the client can use, with the preferred one first. */
std::vector<std::unique_ptr<SecurityMethod>> makeSecurityMethods();

/**
 * Calculate the answer to the challenge of the old VNC password method.
 * @param password   The password. The method uses only 8 bytes.
 * @param challenge  The challenge. The function writes the answer in its place.
 */
void answerVncChallenge(std::string_view password, std::span<std::uint8_t, 16> challenge);

}  // namespace solidvnc::rfb
