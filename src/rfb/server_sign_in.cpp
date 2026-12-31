// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "server_sign_in.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <span>

#include "messages.h"
#include "security.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/text.h"

namespace solidvnc::rfb {
namespace {

constexpr std::uint32_t kMaxCredential = 1024;

/** The sign-in data of all methods. A derived class adds the password. */
class Attempt : public SignInAttempt {
public:
    /**
     * Make the data.
     * @param method    The method.
     * @param security  The protection of the connection.
     */
    Attempt(SignInMethod method, const SecurityInfo& security)
        : method_(method), security_(security) {}
    ~Attempt() override { wipe(password_); }

    SignInMethod method() const noexcept override { return method_; }
    const SecurityInfo& security() const noexcept override { return security_; }
    const std::string& userName() const noexcept override { return userName_; }
    const std::string& password() const noexcept override { return password_; }
    bool matches(std::string_view) const override { return false; }

protected:
    std::string userName_;
    std::string password_;

private:
    SignInMethod method_;
    const SecurityInfo& security_;
};

/**
 * Compare two values. The time does not depend on their contents.
 * @param a  The first value.
 * @param b  The second value.
 */
bool sameSecret(std::span<const std::uint8_t> a, std::span<const std::uint8_t> b) {
    if (a.size() != b.size()) return false;
    volatile std::uint8_t different = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        different = static_cast<std::uint8_t>(different | (a[i] ^ b[i]));
    }
    return different == 0;
}

/** A user name and a password. */
class UserNameAttempt final : public Attempt {
public:
    /**
     * Read the data.
     * @param reader    The data from the client.
     * @param security  The protection of the connection.
     */
    UserNameAttempt(ByteReader& reader, const SecurityInfo& security)
        : Attempt(SignInMethod::UserName, security) {
        const std::uint32_t userLength = reader.u32();
        const std::uint32_t passwordLength = reader.u32();
        userName_ = reader.string(userLength, kMaxCredential, "the user name");
        password_ = reader.string(passwordLength, kMaxCredential, "the password");
    }

    bool matches(std::string_view known) const override {
        const auto bytes = [](std::string_view text) {
            return std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
        };
        return sameSecret(bytes(password_), bytes(known));
    }
};

/** The old VNC password: the client encrypts a random challenge with it. */
class VncPasswordAttempt final : public Attempt {
public:
    /**
     * Send a challenge and read the answer.
     * @param connection  The connection to the client.
     * @param security    The protection of the connection.
     */
    VncPasswordAttempt(Connection& connection, const SecurityInfo& security)
        : Attempt(SignInMethod::VncPassword, security) {
        tls::randomBytes(challenge_);
        connection.send(ByteWriter().bytes(challenge_));
        connection.reader().read(answer_);
    }

    bool matches(std::string_view known) const override {
        std::array<std::uint8_t, 16> expected = challenge_;
        answerVncChallenge(known, expected);
        return sameSecret(expected, answer_);
    }

private:
    std::array<std::uint8_t, 16> challenge_{};
    std::array<std::uint8_t, 16> answer_{};
};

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
    : left_(limit), end_(Clock::now() + limit),
      thread_([this, action = std::move(onExpire)] { wait(action); }) {}

HandshakeTimer::~HandshakeTimer() {
    {
        const std::scoped_lock lock(mutex_);
        stopped_ = true;
    }
    wake_.notify_all();
    thread_.join();
}

void HandshakeTimer::pause() {
    {
        const std::scoped_lock lock(mutex_);
        left_ = end_ - Clock::now();
        paused_ = true;
    }
    wake_.notify_all();
}

void HandshakeTimer::resume() {
    {
        const std::scoped_lock lock(mutex_);
        end_ = Clock::now() + left_;
        paused_ = false;
    }
    wake_.notify_all();
}

bool HandshakeTimer::expired() const {
    const std::scoped_lock lock(mutex_);
    return expired_;
}

void HandshakeTimer::wait(const std::function<void()>& onExpire) {
    std::unique_lock lock(mutex_);
    while (!stopped_) {
        if (paused_) {
            wake_.wait(lock);
        } else if (Clock::now() < end_) {
            wake_.wait_until(lock, end_);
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
    if (decision.accepted) {
        timer_.pause();
        decision = listener_.onApprove();
        timer_.resume();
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
    const auto ask = [this](const SignInAttempt& attempt) {
        timer_.pause();
        const Decision decision = listener_.onSignIn(attempt);
        timer_.resume();
        return decision;
    };
    if (type == kPlainType) return ask(UserNameAttempt(connection_.reader(), security_));
    if (type == kVncPasswordType) {
        security_.weakPassword = security_.encryptionBits == 0;
        return ask(VncPasswordAttempt(connection_, security_));
    }
    return ask(Attempt(SignInMethod::NoPassword, security_));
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
