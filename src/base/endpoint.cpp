// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/base/endpoint.h"

#include <algorithm>
#include <charconv>
#include <stdexcept>

namespace solidvnc {
namespace {

/**
 * Read a number for a port or a display.
 * @param digits  The text of the number.
 */
int parseNumber(std::string_view digits) {
    int value = -1;
    const char* end = digits.data() + digits.size();
    const auto [last, error] = std::from_chars(digits.data(), end, value);
    if (error != std::errc{} || last != end || value < 0 || value > 65535) {
        throw std::invalid_argument("The port or display number is not correct.");
    }
    return value;
}

/**
 * Remove the spaces at the start and at the end.
 * @param text  The text.
 */
std::string_view trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return {};
    return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

}  // namespace

Endpoint parseEndpoint(std::string_view text, std::uint16_t basePort) {
    text = trim(text);
    std::string_view host = text;
    std::string_view rest;
    if (text.starts_with('[')) {
        const auto close = text.find(']');
        if (close == std::string_view::npos) {
            throw std::invalid_argument("The address has no closing bracket.");
        }
        host = text.substr(1, close - 1);
        rest = text.substr(close + 1);
    } else {
        const auto colons = std::count(text.begin(), text.end(), ':');
        const auto first = text.find(':');
        const bool port = colons == 1 || (colons == 2 && text.substr(first, 2) == "::" &&
                                          first + 2 < text.size() && first > 0);
        // All other texts with colons are IPv6 addresses without a port.
        if (port) {
            host = text.substr(0, first);
            rest = text.substr(first);
        }
    }

    int port = basePort;
    if (rest.starts_with("::")) {
        port = parseNumber(rest.substr(2));
    } else if (rest.starts_with(':')) {
        const int number = parseNumber(rest.substr(1));
        port = number < 100 ? basePort + number : number;
    } else if (!rest.empty()) {
        throw std::invalid_argument("There is unknown text after the address.");
    }
    if (port <= 0 || port > 65535) throw std::invalid_argument("The port is not correct.");
    return {host.empty() ? "localhost" : std::string(host), static_cast<std::uint16_t>(port)};
}

}  // namespace solidvnc
