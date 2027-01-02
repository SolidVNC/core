// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "redirection.h"

#include <algorithm>
#include <utility>

#include "../windows_text.h"
#include "solidvnc/base/text.h"

namespace solidvnc::rdp {
namespace {

/** The parts of the message (MS-RDPBCGR 2.2.13.1). */
enum Flag : std::uint32_t {
    Address = 0x1,
    Token = 0x2,
    User = 0x4,
    Domain = 0x8,
    Password = 0x10,
    Stay = 0x80,  ///< The message is only for information.
    FullName = 0x100,
    ShortName = 0x200,
    Addresses = 0x800,
    Url = 0x1000,
    SealedPassword = 0x4000,
    Guid = 0x8000,
    Certificate = 0x10000,
};

/** The largest number of addresses that the client tries. */
constexpr std::uint32_t kMaxAddresses = 16;

/**
 * Get the certificate from its container (MS-RDPBCGR 2.2.13.1.2).
 * @param text  The container, as base64 text in UTF-16.
 */
Bytes readCertificate(ByteView text) {
    constexpr std::uint32_t kCertificate = 32;
    std::string code = fromWindowsText(text);
    std::replace(code.begin(), code.end(), '+', '-');
    std::replace(code.begin(), code.end(), '/', '_');
    while (!code.empty() && code.back() == '=') code.pop_back();
    const std::optional<Bytes> container = fromBase64Url(code);
    if (container) {
        for (PduReader in(*container); in.left() > 0;) {
            const std::uint32_t type = in.u32();
            in.skip(4);
            const ByteView data = in.take(in.u32());
            if (type == kCertificate) return {data.begin(), data.end()};
        }
    }
    throw ProtocolError("The RDP server sent a certificate that is not correct.");
}

}  // namespace

std::vector<Endpoint> Redirection::endpoints(const Endpoint& server) const {
    if (hosts.empty()) return {server};
    std::vector<Endpoint> list;
    for (const std::string& host : hosts) list.push_back({host, server.port});
    return list;
}

void Redirection::change(Account& account) const {
    /** Use a text of the server if there is one, without the 0 at its end. */
    const auto use = [](Bytes& value, const Bytes& text) {
        if (text.empty()) return;
        value = text;
        if (value.size() >= 2 && value[value.size() - 2] == 0 && value.back() == 0) {
            value.resize(value.size() - 2);
        }
    };
    use(account.user, user);
    use(account.domain, domain);
    if (!sealed) use(account.password, password);
}

std::optional<Redirection> readRedirection(PduReader in) {
    in.skip(2 + 2);  // The type and the length.
    Redirection target;
    target.sessionId = in.u32();
    const std::uint32_t flags = in.u32();
    /** Read a part. It is empty if the message does not have it. */
    const auto read = [&](Flag flag) {
        if ((flags & flag) == 0) return Bytes();
        const ByteView data = in.take(in.u32());
        return Bytes(data.begin(), data.end());
    };
    /** Add an address for the destination. */
    const auto addHost = [&](const Bytes& text) {
        std::string host = fromWindowsText(text);
        if (!host.empty() && std::ranges::find(target.hosts, host) == target.hosts.end()) {
            target.hosts.push_back(std::move(host));
        }
    };
    addHost(read(Address));
    target.token = read(Token);
    target.user = read(User);
    target.domain = read(Domain);
    target.password = read(Password);
    const Bytes fullName = read(FullName);
    const Bytes shortName = read(ShortName);
    static_cast<void>(read(Url));
    target.guid = read(Guid);
    if (const Bytes text = read(Certificate); !text.empty()) {
        target.certificate = readCertificate(text);
    }
    if (const Bytes list = read(Addresses); !list.empty()) {
        PduReader items(list);
        const std::uint32_t count = std::min(items.u32(), kMaxAddresses);
        for (std::uint32_t i = 0; i < count; ++i) {
            const ByteView address = items.take(items.u32());
            addHost({address.begin(), address.end()});
        }
    }
    target.sealed = (flags & SealedPassword) != 0;
    if (flags & Stay) return std::nullopt;

    if ((flags & Address) == 0 && !target.token.empty()) {
        target.hosts.clear();  // The client cannot connect directly to the destination.
    } else {
        target.token.clear();
        addHost(fullName);
        addHost(shortName);
    }
    return target;
}

void signInWithRdstls(ByteReader& reader, OutputStream& writer, const Redirection& target) {
    constexpr std::uint16_t kVersion = 1;
    enum Type : std::uint16_t { Functions = 1, Request = 2, Answer = 4 };
    /** Read a message with a known size, and examine its start. */
    const auto receive = [&](Type type, std::size_t size) {
        PduReader in({reader.take(size), size});
        const bool correct = in.u16() == kVersion && in.u16() == type && in.u16() == 1;
        if (!correct) throw ProtocolError("The sign-in message of the RDP server is not correct.");
        return in;
    };
    receive(Functions, 8);

    PduWriter request;
    request.le16(kVersion).le16(Request).le16(1);
    for (const Bytes* text : {&target.guid, &target.user, &target.domain, &target.password}) {
        if (text->size() > 0xFFFF) throw ProtocolError("The sign-in data of the RDP server is too long.");
        request.le16(static_cast<std::uint32_t>(text->size())).add(*text);
    }
    writer.write(request.data());

    switch (receive(Answer, 10).u32()) {
        case 0: return;
        case 0x532:
            throw AuthenticationError("The password is too old. Change it on the server.");
        case 0x533: throw AuthenticationError("The account is disabled.");
        case 0x773:
            throw AuthenticationError(
                "You must change the password on the server before you can connect.");
        case 0x775: throw AuthenticationError("The account is locked.");
        default: throw AuthenticationError("The server did not accept the user name or the password.");
    }
}

}  // namespace solidvnc::rdp
