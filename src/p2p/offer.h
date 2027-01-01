// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <string>
#include <string_view>

#include "transport.h"
#include "address.h"

namespace solidvnc::p2p {

/** The kind of an address. A larger number is a better path. */
enum class CandidateKind : std::uint8_t { Relay = 1, Public = 2, Local = 3 };

/** An address where the other computer can possibly find this one. */
struct Candidate {
    CandidateKind kind = CandidateKind::Local;
    Address address;

    bool operator==(const Candidate&) const = default;
};

/** What a computer tells the other one before a direct connection. The meeting service carries it as a text. */
struct Offer {
    static constexpr std::size_t kMaxCandidates = 32;

    std::string name;       ///< The user name for the STUN messages between the two computers.
    std::string password;   ///< The key for these messages.
    Token token{};          ///< The secret for the data packets.
    std::vector<Candidate> candidates;

    /** Make an offer with new secrets and no candidates. */
    static Offer create();

    /**
     * Read an offer.
     * @param text  The text from toText().
     * @throws ProtocolError  The text is not an offer.
     */
    static Offer parse(std::string_view text);

    /** Get the offer as a text with letters, numbers, "-" and "_". */
    std::string toText() const;
};

}  // namespace solidvnc::p2p
