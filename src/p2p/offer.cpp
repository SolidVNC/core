// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "offer.h"

#include <algorithm>

#include "crypto.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/text.h"

namespace solidvnc::p2p {
namespace {

constexpr std::uint8_t kVersion = 1;
constexpr std::size_t kNameBytes = 6, kPasswordBytes = 18;  // They are 8 and 24 letters.
constexpr std::size_t kNameSize = 8, kPasswordSize = 24;
constexpr std::uint8_t kV6Flag = 0x80;

/**
 * Get a secret text.
 * @param size  The number of random bytes.
 */
std::string randomText(std::size_t size) {
    Bytes bytes(size);
    tls::check(psa_generate_random(bytes.data(), bytes.size()), "make a random number");
    return toBase64Url(bytes);
}

}  // namespace

Offer Offer::create() {
    tls::useCrypto();
    Offer offer;
    offer.name = randomText(kNameBytes);
    offer.password = randomText(kPasswordBytes);
    tls::check(psa_generate_random(offer.token.data(), offer.token.size()), "make a random number");
    return offer;
}

Offer Offer::parse(std::string_view text) {
    const ProtocolError incorrect("The connection data of the other computer is not correct.");
    constexpr std::size_t kSecrets = 1 + kNameSize + kPasswordSize + std::tuple_size_v<Token>;
    const auto data = fromBase64Url(text);
    if (!data || data->size() < kSecrets || data->front() != kVersion) throw incorrect;
    const auto at = [&](std::size_t position) { return data->begin() + static_cast<std::ptrdiff_t>(position); };
    Offer offer;
    offer.name.assign(at(1), at(1 + kNameSize));
    offer.password.assign(at(1 + kNameSize), at(1 + kNameSize + kPasswordSize));
    std::copy_n(at(1 + kNameSize + kPasswordSize), offer.token.size(), offer.token.begin());
    for (std::size_t i = kSecrets; i < data->size();) {
        Candidate candidate;
        const std::uint8_t kind = (*data)[i] & ~kV6Flag;
        candidate.address.isV6 = ((*data)[i] & kV6Flag) != 0;
        const std::size_t size = candidate.address.bytes().size();
        if (kind < 1 || kind > 3 || i + 3 + size > data->size() || offer.candidates.size() == kMaxCandidates) throw incorrect;
        candidate.kind = static_cast<CandidateKind>(kind);
        candidate.address.port = static_cast<std::uint16_t>((*data)[i + 1] << 8 | (*data)[i + 2]);
        std::copy_n(at(i + 3), size, candidate.address.ip.begin());
        offer.candidates.push_back(candidate);
        i += 3 + size;
    }
    return offer;
}

std::string Offer::toText() const {
    Bytes data{kVersion};
    data.insert(data.end(), name.begin(), name.end());
    data.insert(data.end(), password.begin(), password.end());
    data.insert(data.end(), token.begin(), token.end());
    for (const Candidate& item : candidates) {
        data.push_back(static_cast<std::uint8_t>(static_cast<std::uint8_t>(item.kind) | (item.address.isV6 ? kV6Flag : 0)));
        data.push_back(static_cast<std::uint8_t>(item.address.port >> 8));
        data.push_back(static_cast<std::uint8_t>(item.address.port));
        data.insert(data.end(), item.address.bytes().begin(), item.address.bytes().end());
    }
    return toBase64Url(data);
}

}  // namespace solidvnc::p2p
