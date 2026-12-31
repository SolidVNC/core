// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/base/identity.h"

#include <istream>
#include <ostream>
#include <stdexcept>

namespace solidvnc {

KnownServers::Match KnownServers::check(const std::string& address,
                                        const ServerIdentity& identity) const {
    const auto found = servers_.find(address);
    if (found == servers_.end()) return Match::New;
    return found->second == identity.fingerprint ? Match::Same : Match::Changed;
}

void KnownServers::remember(const std::string& address, const ServerIdentity& identity) {
    if (address.empty() || address.find_first_of("\r\n") != std::string::npos) {
        throw std::invalid_argument("The address of the server is not correct.");
    }
    servers_[address] = identity.fingerprint;
}

void KnownServers::load(std::istream& file) {
    // A SHA-256 value has 32 bytes: 64 digits and 31 colons.
    constexpr std::size_t kLength = 95;
    std::map<std::string, std::string> servers;
    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        if (line.size() < kLength + 2 || line.find(' ') != kLength) {
            throw std::runtime_error("The list of known servers has an incorrect line.");
        }
        servers[line.substr(kLength + 1)] = line.substr(0, kLength);
    }
    servers_ = std::move(servers);
}

void KnownServers::save(std::ostream& file) const {
    for (const auto& [address, fingerprint] : servers_) {
        file << fingerprint << ' ' << address << '\n';
    }
}

}  // namespace solidvnc
