// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The messages of the sign-in between two SolidVNC computers, and the client
// side of it. docs/sign-in.md describes them.
#pragma once

#include <memory>
#include <span>
#include <string_view>
#include <vector>

#include "security.h"
#include "solidvnc/base/byte_reader.h"
#include "solidvnc/base/byte_writer.h"
#include "solidvnc/base/sign_in.h"

namespace solidvnc::rfb {

/** The longest user name, password or value of a method, in bytes. */
inline constexpr std::uint32_t kMaxCredential = 1024;

/** The number of the method with a user name and a password. TokenType has the others. */
inline constexpr std::uint8_t kPasswordMethod = 1;

/** The maximum number of single sign-on methods of a server. */
inline constexpr std::size_t kMaxTokenMethods = 16;

/** The next step of the sign-in. The server sends it. */
enum class SignInStep : std::uint8_t { End = 0, Questions = 1, Token = 2 };

/**
 * Add a text with its length (2 bytes).
 * @param message  The message.
 * @param text     The text, with up to 65535 bytes.
 */
void putText(ByteWriter& message, std::string_view text);

/**
 * Add a token with its length (2 bytes).
 * @param message  The message.
 * @param token    The token.
 * @throws std::invalid_argument  The token is too long.
 */
void putToken(ByteWriter& message, std::span<const std::uint8_t> token);

/**
 * Read a text with its length.
 * @param reader  The source.
 * @param limit   The maximum number of bytes.
 * @param what    The name of the item, for the error message.
 */
std::string readText(ByteReader& reader, std::uint32_t limit, const char* what);

/**
 * Read a token with its length.
 * @param reader  The source.
 */
std::vector<std::uint8_t> readToken(ByteReader& reader);

/**
 * Tell if the values of a method are permitted.
 * @param method  The method.
 */
bool isCorrect(const TokenMethod& method);

/**
 * Make the client side of the sign-in.
 * @param type  The number of the security type.
 */
std::unique_ptr<SecurityMethod> makeSolidSignIn(std::uint32_t type);

}  // namespace solidvnc::rfb
