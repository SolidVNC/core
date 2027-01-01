// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "gateway_messages.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <span>

#include "solidvnc/base/error.h"
#include "solidvnc/base/text.h"

namespace solidvnc::p2p {
namespace {

constexpr std::size_t kMaxServers = 16;
constexpr std::array<std::string_view, 3> kTurnWords{"TURN", "TURNTCP", "TURNTLS"};  ///< In the sequence of TurnTransport.

/**
 * Divide a text.
 * @param text       The text.
 * @param separator  The character between two parts.
 */
std::vector<std::string> split(std::string_view text, char separator) {
    std::vector<std::string> parts;
    for (;;) {
        const std::size_t end = text.find(separator);
        parts.emplace_back(text.substr(0, end));
        if (end == std::string_view::npos) return parts;
        text.remove_prefix(end + 1);
    }
}

/** Stop because of an incorrect message. */
[[noreturn]] void throwIncorrect() { throw ProtocolError("The gateway sent an incorrect message."); }

/**
 * Read the text in a base64url word.
 * @param word  The word.
 */
std::string decodeWord(std::string_view word) {
    const auto bytes = fromBase64Url(word);
    if (!bytes) throwIncorrect();
    return {bytes->begin(), bytes->end()};
}

/**
 * Read the address of a server.
 * @param parts    The kind of the server, the host, the port, and possibly more.
 * @param gateway  The host of the gateway.
 */
Endpoint readAddress(const std::vector<std::string>& parts, const std::string& gateway) {
    Endpoint result{parts[1] == kNoWord ? gateway : parts[1], 0};
    const std::string& port = parts[2];
    const auto [end, error] = std::from_chars(port.data(), port.data() + port.size(), result.port);
    if (result.host.empty() || error != std::errc{} || end != port.data() + port.size() || result.port == 0) throwIncorrect();
    return result;
}

}  // namespace

std::optional<GatewayMessage> GatewayReader::next() {
    std::size_t end;
    while ((end = buffer_.find('\n')) == std::string::npos) {
        if (buffer_.size() > kMaxLine) throwIncorrect();
        std::array<std::uint8_t, 1024> data;
        const std::size_t size = in_.readSome(data);
        if (size == 0) return std::nullopt;
        buffer_.append(data.begin(), data.begin() + static_cast<std::ptrdiff_t>(size));
    }
    const std::string line = buffer_.substr(0, end);
    buffer_.erase(0, end + 1);
    const bool printable = std::ranges::all_of(line, [](char letter) { return letter >= ' ' && letter <= '~'; });
    GatewayMessage words = split(line, ' ');
    const bool empty = std::ranges::any_of(words, [](const std::string& word) { return word.empty(); });
    if (line.size() > kMaxLine || !printable || empty) throwIncorrect();
    return words;
}

void writeGatewayMessage(OutputStream& out, const GatewayMessage& message) {
    std::string line;
    for (const std::string& word : message) line += (line.empty() ? "" : " ") + word;
    line += '\n';
    out.write({reinterpret_cast<const std::uint8_t*>(line.data()), line.size()});
}

void addServers(const GatewayMessage& message, const std::string& gateway, DirectOptions& options) {
    if (message.size() > kMaxServers + 1) throwIncorrect();
    for (const std::string& word : std::span(message).subspan(1)) {
        const std::vector<std::string> parts = split(word, ',');
        if (parts[0] == "STUN" && parts.size() == 3) {
            options.stunServers.push_back(readAddress(parts, gateway));
        } else if (const auto kind = std::ranges::find(kTurnWords, parts[0]); kind != kTurnWords.end() && parts.size() == 5) {
            options.turnServers.push_back({readAddress(parts, gateway), decodeWord(parts[3]), decodeWord(parts[4]),
                                           static_cast<TurnTransport>(kind - kTurnWords.begin())});
        }
    }
}

void throwGatewayError(const GatewayMessage& message) {
    const std::string cause = message.size() > 1 ? message[1] : "";
    if (cause == "VERSION") throw UnsupportedError("The gateway needs a different version of SolidVNC.");
    if (cause == "ACCESS") throw AuthenticationError("The access key of the gateway is not correct.");
    if (cause == "UNKNOWN") throw RefusedError("No computer with this code is connected to the gateway.");
    if (cause == "REFUSED") throw RefusedError("The other computer did not accept the connection.");
    if (cause == "BUSY") throw LimitError("The gateway has too many connections. Try again later.");
    throw NetworkError("The gateway could not do the request.");
}

}  // namespace solidvnc::p2p
