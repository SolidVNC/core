// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "errors.h"

#include <freerdp/error.h>
#include <freerdp/freerdp.h>

#include <string>

#include "solidvnc/base/error.h"

namespace solidvnc::rdp {
namespace {

/** The text for the errors that a user sees frequently. */
struct KnownError {
    std::uint32_t code;
    EndReason reason;
    const char* message;
};

const KnownError kKnownErrors[] = {
    {FREERDP_ERROR_DNS_ERROR, EndReason::NetworkError, "The name of the server is not known."},
    {FREERDP_ERROR_DNS_NAME_NOT_FOUND, EndReason::NetworkError,
     "The name of the server is not known."},
    {FREERDP_ERROR_CONNECT_FAILED, EndReason::NetworkError, "Cannot connect to the server."},
    {FREERDP_ERROR_CONNECT_TRANSPORT_FAILED, EndReason::NetworkError,
     "The network connection failed."},
    {FREERDP_ERROR_CONNECT_ACTIVATION_TIMEOUT, EndReason::TimedOut,
     "The server was too slow to start the session."},
    {FREERDP_ERROR_CONNECT_CANCELLED, EndReason::Cancelled, "The user stopped the connection."},
    {FREERDP_ERROR_TLS_CONNECT_FAILED, EndReason::EncryptionFailed,
     "The two computers could not make a secure connection."},
    {FREERDP_ERROR_SECURITY_NEGO_CONNECT_FAILED, EndReason::EncryptionFailed,
     "The server does not have a secure connection method that this client knows."},
    {FREERDP_ERROR_AUTHENTICATION_FAILED, EndReason::AuthenticationFailed,
     "The server did not accept the user name or the password."},
    {FREERDP_ERROR_CONNECT_LOGON_FAILURE, EndReason::AuthenticationFailed,
     "The server did not accept the user name or the password."},
    {FREERDP_ERROR_CONNECT_WRONG_PASSWORD, EndReason::AuthenticationFailed,
     "The server did not accept the user name or the password."},
    {FREERDP_ERROR_CONNECT_NO_OR_MISSING_CREDENTIALS, EndReason::AuthenticationFailed,
     "The server wants a user name and a password."},
    {FREERDP_ERROR_CONNECT_PASSWORD_EXPIRED, EndReason::AuthenticationFailed,
     "The password is too old. Change it on the server."},
    {FREERDP_ERROR_CONNECT_PASSWORD_MUST_CHANGE, EndReason::AuthenticationFailed,
     "You must change the password on the server before you can connect."},
    {FREERDP_ERROR_CONNECT_ACCOUNT_DISABLED, EndReason::AuthenticationFailed,
     "The account is disabled."},
    {FREERDP_ERROR_CONNECT_ACCOUNT_LOCKED_OUT, EndReason::AuthenticationFailed,
     "The account is locked."},
    {FREERDP_ERROR_CONNECT_ACCESS_DENIED, EndReason::AuthenticationFailed,
     "The server did not permit the access."},
    {FREERDP_ERROR_CONNECT_LOGON_TYPE_NOT_GRANTED, EndReason::AuthenticationFailed,
     "The account has no permission for remote connections."},
    {FREERDP_ERROR_INSUFFICIENT_PRIVILEGES, EndReason::AuthenticationFailed,
     "The account has no permission for remote connections."},
    {FREERDP_ERROR_SERVER_INSUFFICIENT_PRIVILEGES, EndReason::AuthenticationFailed,
     "The account has no permission for remote connections."},
    {FREERDP_ERROR_SERVER_DENIED_CONNECTION, EndReason::Refused,
     "The server refused the connection."},
    {FREERDP_ERROR_DISCONNECTED_BY_OTHER_CONNECTION, EndReason::ServerClosed,
     "A different computer took the session."},
    {FREERDP_ERROR_LOGOFF_BY_USER, EndReason::ServerClosed, "The remote user signed out."},
    {FREERDP_ERROR_RPC_INITIATED_LOGOFF, EndReason::ServerClosed,
     "An administrator signed out the session."},
    {FREERDP_ERROR_RPC_INITIATED_DISCONNECT, EndReason::ServerClosed,
     "An administrator closed the session."},
    {FREERDP_ERROR_IDLE_TIMEOUT, EndReason::ServerClosed,
     "The server closed the session because nobody used it."},
};

}  // namespace

void throwError(std::uint32_t code, bool connected) {
    for (const KnownError& known : kKnownErrors) {
        if (known.code == code) throw Error(known.reason, known.message);
    }
    if (code == FREERDP_ERROR_SUCCESS) {
        throw ServerClosedError("The server closed the connection.");
    }
    const char* text = freerdp_get_last_error_string(code);
    const std::string message = "The RDP connection stopped: " + std::string(text ? text : "?");
    // The server gives the codes of this class to tell why it stops.
    if (connected || GET_FREERDP_ERROR_CLASS(code) == FREERDP_ERROR_ERRINFO_CLASS) {
        throw ServerClosedError(message);
    }
    throw ProtocolError(message);
}

}  // namespace solidvnc::rdp
