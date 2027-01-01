// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "server_sign_in.h"

#include <algorithm>
#include <charconv>

#include "messages.h"
#include "sign_in_attempts.h"
#include "solid_sign_in.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/text.h"

namespace solidvnc::rfb {
namespace {

/**
 * Add the reason for a refusal to a message.
 * @param message  The message.
 * @param reason   The UTF-8 text.
 */
void putReason(ByteWriter& message, const std::string& reason) {
    const std::string text = utf8ToLatin1(reason).substr(0, kMaxText);
    message.u32(static_cast<std::uint32_t>(text.size())).text(text);
}

}  // namespace

// --- HandshakeTimer ---

HandshakeTimer::HandshakeTimer(std::chrono::milliseconds limit, std::function<void()> onExpire)
    : end_(Clock::now() + limit),
      thread_([this, action = std::move(onExpire)] { wait(action); }) {}

HandshakeTimer::~HandshakeTimer() {
    {
        const std::scoped_lock lock(mutex_);
        stopped_ = true;
    }
    wake_.notify_all();
    thread_.join();
}

HandshakeTimer::TimeLeft HandshakeTimer::change(TimeLeft left) {
    TimeLeft before;
    {
        const std::scoped_lock lock(mutex_);
        const Clock::time_point now = Clock::now();
        if (end_) before = *end_ - now;
        end_.reset();
        if (left) end_ = now + *left;
    }
    wake_.notify_all();
    return before;
}

bool HandshakeTimer::expired() const {
    const std::scoped_lock lock(mutex_);
    return expired_;
}

void HandshakeTimer::wait(const std::function<void()>& onExpire) {
    std::unique_lock lock(mutex_);
    while (!stopped_) {
        if (!end_) {
            wake_.wait(lock);
        } else if (const Clock::time_point end = *end_; Clock::now() < end) {
            wake_.wait_until(lock, end);
        } else {
            expired_ = true;
            lock.unlock();
            return onExpire();
        }
    }
}

// --- ServerSignIn ---

void ServerSignIn::run() {
    readVersion();
    std::uint32_t type = selectType();
    const bool encrypted = type == kVeNCryptType;
    if (encrypted) type = startEncryption();

    Decision decision = signIn(type);
    if (type == kX509Solid) connection_.send(ByteWriter().u8(static_cast<std::uint8_t>(SignInStep::End)));
    if (decision.accepted) {
        const TimeLimit none(timer_, {});
        decision = listener_.onApprove();
    }
    sendResult(decision, encrypted || type != kNoneType || minor_ == 8);
}

void ServerSignIn::readVersion() {
    connection_.send(ByteWriter().text("RFB 003.008\n"));
    const std::uint8_t* bytes = connection_.reader().take(12);
    const std::string_view text(reinterpret_cast<const char*>(bytes), 12);
    int minor = 0;
    const auto result = std::from_chars(text.data() + 8, text.data() + 11, minor);
    if (text.substr(0, 8) != "RFB 003." || text[11] != '\n' || result.ec != std::errc() ||
        result.ptr != text.data() + 11) {
        throw ProtocolError("The other computer is not a VNC client.");
    }
    minor_ = minor >= 8 ? 8 : minor == 7 ? 7 : 3;
}

std::uint32_t ServerSignIn::selectType() {
    std::vector<std::uint8_t> offered;
    // Version 3.3 cannot select a type, thus these clients have no encryption.
    if (minor_ > 3) offered.push_back(kVeNCryptType);
    if (options_.minimumKeyBits == 0) {
        if (options_.acceptVncPassword) offered.push_back(kVncPasswordType);
        if (options_.acceptNoPassword) offered.push_back(kNoneType);
    }
    if (offered.empty()) {
        ByteWriter message;
        putReason(message.u32(0), "The server requires encryption, and this viewer has none.");
        connection_.send(message);
        throw UnsupportedError("The client is too old for encryption.");
    }
    if (minor_ == 3) {
        connection_.send(ByteWriter().u32(offered.front()));
        return offered.front();
    }
    connection_.send(ByteWriter().u8(static_cast<std::uint8_t>(offered.size())).bytes(offered));
    const std::uint8_t type = connection_.reader().u8();
    if (std::find(offered.begin(), offered.end(), type) == offered.end()) {
        throw ProtocolError("The client selected a security type that the server did not offer.");
    }
    return type;
}

std::uint32_t ServerSignIn::startEncryption() {
    /** One subtype with a certificate, and its method. */
    struct Subtype {
        bool permitted;
        std::uint32_t number;
        std::uint32_t type;
    };
    const Subtype subtypes[] = {
        {options_.acceptUserName || !options_.tokens.empty(), kX509Solid, kX509Solid},
        {options_.acceptUserName, kX509Plain, kPlainType},
        {options_.acceptVncPassword, kX509Vnc, kVncPasswordType},
        {options_.acceptNoPassword, kX509None, kNoneType},
    };

    ByteReader& reader = connection_.reader();
    connection_.send(ByteWriter().u8(0).u8(2));
    const int major = reader.u8();
    const int minor = reader.u8();
    if (major != 0 || minor != 2) {
        connection_.send(ByteWriter().u8(1));
        throw UnsupportedError("The client uses a different version of VeNCrypt.");
    }
    ByteWriter offer;
    offer.u8(0).u8(static_cast<std::uint8_t>(
        std::count_if(std::begin(subtypes), std::end(subtypes),
                      [](const Subtype& subtype) { return subtype.permitted; })));
    for (const Subtype& subtype : subtypes) {
        if (subtype.permitted) offer.u32(subtype.number);
    }
    connection_.send(offer);

    const std::uint32_t number = reader.u32();
    const auto* selected =
        std::find_if(std::begin(subtypes), std::end(subtypes), [&](const Subtype& subtype) {
            return subtype.permitted && subtype.number == number;
        });
    if (selected == std::end(subtypes)) {
        connection_.send(ByteWriter().u8(0));
        throw UnsupportedError("The client has no encryption method that the server permits.");
    }
    connection_.send(ByteWriter().u8(1));
    auto stream = tls::TlsStream::accept(connection_.network(), credentials_,
                                         {std::max(options_.minimumKeyBits, 128)});
    security_ = {stream->description(), stream->keyBits(), false, true};
    connection_.protect(std::move(stream));
    return selected->type;
}

Decision ServerSignIn::signIn(std::uint32_t type) {
    const auto attempt = readAttempt(type);
    const TimeLimit none(timer_, {});
    return listener_.onSignIn(*attempt);
}

std::unique_ptr<SignInAttempt> ServerSignIn::readAttempt(std::uint32_t type) {
    // The person at the client now examines the server and types the password.
    const TimeLimit limit(timer_, options_.answerTimeout);
    switch (type) {
        case kPlainType: return std::make_unique<UserNameAttempt>(connection_.reader(), security_);
        case kVncPasswordType:
            security_.weakPassword = security_.encryptionBits == 0;
            return std::make_unique<VncPasswordAttempt>(connection_, security_);
        case kX509Solid:
            return std::make_unique<SolidAttempt>(connection_, security_, credentials_, options_,
                                                  [this](const std::function<void()>& action) {
                                                      const TimeLimit next(timer_, options_.answerTimeout);
                                                      action();
                                                  });
        default: return std::make_unique<Attempt>(SignInMethod::NoPassword, security_);
    }
}

void ServerSignIn::sendResult(const Decision& decision, bool hasResult) {
    if (hasResult) {
        ByteWriter message;
        message.u32(decision.accepted ? 0 : 1);
        if (!decision.accepted && minor_ == 8) putReason(message, decision.reason);
        connection_.send(message);
    }
    if (!decision.accepted) throw AuthenticationError(decision.reason);
}

}  // namespace solidvnc::rfb
