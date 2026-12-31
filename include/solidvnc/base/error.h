// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <stdexcept>
#include <string>

namespace solidvnc {

/** The cause of the end of a session. */
enum class EndReason {
    Stopped,               ///< The local user stopped the session.
    ServerClosed,          ///< The other computer closed the connection.
    NetworkError,          ///< The network connection failed.
    ProtocolError,         ///< The other computer sent data that is not correct.
    AuthenticationFailed,  ///< The server did not accept the credentials.
    Refused,               ///< The server refused the connection before the sign-in.
    Cancelled,             ///< The local user gave no credentials.
    Unsupported,           ///< The two computers have no common method.
    EncryptionFailed,      ///< The two computers could not make a secure connection.
    LimitExceeded,         ///< The other computer asked for more than the limits permit.
    TimedOut,              ///< The other computer was too slow in the handshake.
    InternalError,         ///< The local computer had a failure.
};

/** The base class of all SolidVNC exceptions. Each error knows how it ends a session. */
class Error : public std::runtime_error {
public:
    /**
     * Make an error.
     * @param reason   The end reason that a session reports for this error.
     * @param message  A message for a person.
     */
    Error(EndReason reason, const std::string& message)
        : std::runtime_error(message), reason_(reason) {}

    /** Get the end reason. */
    EndReason reason() const noexcept { return reason_; }

private:
    EndReason reason_;
};

/**
 * An error type with a fixed end reason.
 * @tparam Reason  The end reason.
 */
template <EndReason Reason>
class ErrorOf : public Error {
public:
    /**
     * Make an error.
     * @param message  A message for a person.
     */
    explicit ErrorOf(const std::string& message) : Error(Reason, message) {}
};

using NetworkError = ErrorOf<EndReason::NetworkError>;
using ServerClosedError = ErrorOf<EndReason::ServerClosed>;
using ProtocolError = ErrorOf<EndReason::ProtocolError>;
using AuthenticationError = ErrorOf<EndReason::AuthenticationFailed>;
using RefusedError = ErrorOf<EndReason::Refused>;
using CancelledError = ErrorOf<EndReason::Cancelled>;
using UnsupportedError = ErrorOf<EndReason::Unsupported>;
using EncryptionError = ErrorOf<EndReason::EncryptionFailed>;
using LimitError = ErrorOf<EndReason::LimitExceeded>;
using TimeoutError = ErrorOf<EndReason::TimedOut>;

}  // namespace solidvnc
