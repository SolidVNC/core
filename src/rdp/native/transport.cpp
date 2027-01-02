// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "transport.h"

#include "credssp.h"
#include "solidvnc/base/approval.h"
#include "solidvnc/base/text.h"

namespace solidvnc::rdp {
namespace {

// The security methods (MS-RDPBCGR 2.2.1.1.1).
constexpr std::uint32_t kTls = 1;
constexpr std::uint32_t kNla = 2;
constexpr std::uint32_t kRdstls = 4;  ///< A password that the first server sealed for this one.
constexpr std::uint32_t kNlaWithResult = 8;  ///< NLA, and then the server permits the access.

constexpr std::uint8_t kTpktVersion = 3;
constexpr std::size_t kTpktSize = 4;
constexpr std::uint8_t kDataHeader[] = {2, 0xF0, 0x80};  ///< The X.224 header of all data.
/** The reader must have space for the largest packet. */
constexpr std::size_t kReaderSize = 128 * 1024;

/**
 * Stop with a message that tells why the server refused all methods.
 * @param code  The code of the server.
 */
[[noreturn]] void throwRefusal(std::uint32_t code) {
    switch (code) {
        case 2:  // The server has no TLS.
        case 3:  // The server has no certificate.
        case 4:
            throw UnsupportedError("The server has only the old RDP encryption, which is not safe.");
        case 1:
        case 5:
            throw UnsupportedError("The server wants a sign-in method that this client refused.");
        default:
            throw UnsupportedError("The server wants a security method that SolidVNC does not have.");
    }
}

}  // namespace

Transport::Transport(std::unique_ptr<Stream> network)
    : network_(std::move(network)), active_(network_.get()), reader_(*network_, kReaderSize) {}

void Transport::negotiate(const Redirection* redirection) {
    constexpr std::size_t kMaxRoutingData = 200;  ///< The length of the header has one byte.
    const ByteView token = redirection != nullptr ? ByteView(redirection->token) : ByteView();
    if (token.size() > kMaxRoutingData) throw ProtocolError("The address data of the RDP server is too long.");
    const bool sealed = redirection != nullptr && redirection->sealed;
    const std::uint32_t methods = sealed ? kTls | kRdstls : kTls | kNla | kNlaWithResult;
    PduWriter request;
    // X.224 Connection Request. The length does not include its own byte.
    request.u8(static_cast<std::uint8_t>(14 + token.size())).u8(0xE0).zeros(5).add(token);
    request.add({1, 0}).le16(8).le32(methods);
    PduWriter packet;
    packet.add({kTpktVersion, 0}).u16(static_cast<std::uint16_t>(kTpktSize + request.size()));
    packet.bytes(request.data());
    sendPacket(packet.data());

    if (reader_.u8() != kTpktVersion) {
        throw ProtocolError("The computer at this address is not an RDP server.");
    }
    reader_.skip(1);
    const std::size_t size = reader_.u16();
    if (size < kTpktSize + 7) throw ProtocolError("The answer of the RDP server is too short.");
    const std::size_t length = size - kTpktSize;
    PduReader answer({reader_.take(length), length});
    answer.skip(1);
    if ((answer.u8() & 0xF0) != 0xD0) throw RefusedError("The RDP server refused the connection.");
    answer.skip(5);
    // Windows XP and older servers do not answer the question.
    if (answer.left() < 8) throwRefusal(2);
    const std::uint8_t type = answer.u8();
    answer.skip(3);
    const std::uint32_t value = answer.u32();
    if (type != 2) throwRefusal(value);
    if (value == 0) throwRefusal(2);
    if (value != kTls && (value & methods) != value) throwRefusal(0);
    protocol_ = value;
}

void Transport::secure(SessionListener& listener, const std::string& host,
                       const ClientOptions& options, std::optional<Credentials>& credentials,
                       const Redirection* redirection) {
    negotiate(redirection);
    tls::ClientSettings settings;
    settings.minimumKeyBits = options.minimumKeyBits;
    settings.oldCiphers = true;
    auto secure = tls::TlsStream::connect(*network_, settings);

    const std::optional<ServerIdentity> identity = secure->identity();
    if (!identity) throw EncryptionError("The RDP server has no certificate.");
    const SecurityInfo security{secure->description(), secure->keyBits(), false, true};
    approveSecurity(listener, security, options.minimumKeyBits);
    if (redirection == nullptr || redirection->certificate.empty()) {
        approveIdentity(listener, *identity);
    } else if (tls::identityFromDer(redirection->certificate).fingerprint != identity->fingerprint) {
        // The user accepted the first server, and that one knows this certificate.
        throw EncryptionError("The certificate of the second RDP server is not correct. This can be an attack.");
    }
    if (protocol_ != kRdstls && !credentials) credentials = askCredentials(listener, {security, true});
    {
        const std::scoped_lock lock(sendMutex_);
        reader_.setSource(*secure);
        secure_ = std::move(secure);
        active_ = secure_.get();
    }
    if (protocol_ == kTls) return;
    if (protocol_ == kRdstls) return signInWithRdstls(reader_, *secure_, *redirection);

    signInWithNla(reader_, *secure_, secure_->publicKey(), *credentials, host);
    if (protocol_ == kNlaWithResult) {
        const std::uint8_t* const result = reader_.take(4);
        if (PduReader({result, 4}).u32() != 0) {
            throw AuthenticationError("The account has no permission for remote connections.");
        }
    }
}

Packet Transport::receive() {
    const std::uint8_t first = reader_.u8();
    if (first == kTpktVersion) {
        reader_.skip(1);
        const std::size_t size = reader_.u16();
        if (size < kTpktSize + sizeof kDataHeader) {
            throw ProtocolError("A packet of the RDP server is too short.");
        }
        const std::size_t length = size - kTpktSize;
        const ByteView data(reader_.take(length), length);
        // Type 0x80 is the end of the connection.
        if (data[1] == 0x80) throw ServerClosedError("The server closed the connection.");
        if (data[0] != kDataHeader[0] || data[1] != kDataHeader[1]) {
            throw ProtocolError("A packet of the RDP server is not correct.");
        }
        return {false, 0, data.subspan(sizeof kDataHeader)};
    }
    if ((first & 3) != 0) throw ProtocolError("A packet of the RDP server is not correct.");
    std::size_t size = reader_.u8();
    std::size_t header = 2;
    if (size & 0x80) {
        size = (size & 0x7F) << 8 | reader_.u8();
        header = 3;
    }
    if (size <= header) throw ProtocolError("A packet of the RDP server is too short.");
    return {true, first, {reader_.take(size - header), size - header}};
}

void Transport::send(ByteView data) {
    PduWriter packet;
    packet.add({kTpktVersion, 0});
    packet.u16(static_cast<std::uint16_t>(kTpktSize + sizeof kDataHeader + data.size()));
    packet.add(kDataHeader).add(data);
    sendPacket(packet.data());
}

void Transport::sendPacket(ByteView packet) {
    const std::scoped_lock lock(sendMutex_);
    active_->write(packet);
}

}  // namespace solidvnc::rdp
