// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <iosfwd>
#include <map>
#include <string>
#include <string_view>

namespace solidvnc {

/**
 * The data that shows which computer is at the other end.
 *
 * It comes from the certificate of the server. Two persons can compare the
 * catchphrase by telephone.
 */
struct ServerIdentity {
    std::string fingerprint;  ///< The SHA-256 value of the certificate, as "AB:CD:...".
    std::string catchphrase;  ///< Some words that are made from the fingerprint.
    std::string subject;      ///< The name in the certificate. Anyone can write a false name.
};

/**
 * The list of the servers that the user accepted before.
 *
 * The file has one line for each server: the fingerprint, a space and the
 * address.
 */
class KnownServers {
public:
    /** The result of check(). */
    enum class Match {
        New,      ///< The list does not have the address.
        Same,     ///< The server has the same certificate as before.
        Changed,  ///< The certificate is different. This can be an attack.
    };

    /**
     * Compare a server with the list.
     * @param address   The address, as the user knows it.
     * @param identity  The identity of the server.
     */
    Match check(const std::string& address, const ServerIdentity& identity) const;

    /**
     * Add a server, or replace its fingerprint.
     * @param address   The address, as the user knows it. It must not contain a line end.
     * @param identity  The identity that the user accepted.
     */
    void remember(const std::string& address, const ServerIdentity& identity);

    /**
     * Tell if the list has an address. A known server that suddenly offers no
     * certificate can be an attack.
     * @param address  The address.
     */
    bool knows(const std::string& address) const { return servers_.contains(address); }

    /**
     * Remove a server.
     * @param address  The address.
     */
    void forget(const std::string& address) { servers_.erase(address); }

    /**
     * Read a list. It replaces the current list.
     * @param file  The source.
     * @throws std::runtime_error  A line is not correct.
     */
    void load(std::istream& file);

    /**
     * Write the list.
     * @param file  The destination.
     */
    void save(std::ostream& file) const;

private:
    std::map<std::string, std::string> servers_;  ///< Address to fingerprint.
};

}  // namespace solidvnc
