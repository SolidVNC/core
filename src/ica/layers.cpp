// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// docs/ica.md describes the formats.
#include "layers.h"

#include <algorithm>
#include <chrono>
#include <optional>
#include <random>
#include <span>
#include <string_view>

#include "expander.h"
#include "solidvnc/base/error.h"

namespace solidvnc::ica {
namespace {

/**
 * Fill bytes with numbers from the clock. They are not secure, and they do not
 * need to be: the client sends its key as plain text. std::random_device has
 * a function that Windows 95 does not have.
 * @param out  The bytes.
 */
void fillBytes(std::span<std::uint8_t> out) {
    const auto time = std::chrono::steady_clock::now().time_since_epoch().count();
    std::minstd_rand numbers(static_cast<std::minstd_rand::result_type>(time));
    for (std::uint8_t& byte : out) byte = static_cast<std::uint8_t>(numbers() >> 8);
}

/** Select a key for the Basic encryption. */
std::uint8_t makeKey() {
    std::uint8_t key = 0;
    fillBytes({&key, 1});
    return key;
}

/**
 * Remove the header byte of a layer.
 * @param data  The buffer.
 * @return The header.
 */
std::uint8_t removeHeader(Bytes& data) {
    if (data.empty()) throw ProtocolError("The Citrix server sent an empty buffer.");
    const std::uint8_t header = data.front();
    data.erase(data.begin());
    return header;
}

/**
 * The "Basic" encryption. Each byte also changes the next one.
 *
 * After the sign-in, a server can stop the encryption or make it permanent.
 * The data then has no header.
 */
class BasicEncryption final : public Layer {
public:
    /**
     * Make the layer.
     * @param key  The key, or nothing to select one.
     */
    explicit BasicEncryption(std::optional<std::uint8_t> key)
        : key_(key ? *key : makeKey()) {}

    std::uint8_t identifier() const override { return kBasicEncryption; }

    Received receive(Bytes& data) override {
        if (receiveMode_ != kHeaders) {
            if (receiveMode_ == kPermanent) decrypt(data);
            return {!data.empty(), false};
        }
        const std::uint8_t type = removeHeader(data);
        switch (type) {
            case kPlain:
                return {true, false};
            case kEncrypted:
                decrypt(data);
                return {true, false};
            case kStart:
                receiveChain_ = firstChain();
                answer_ = kKey;
                return {false, true};
            case kOff:
            case kPermanent:
                decrypt(data);
                if (data.size() != kModeLength || !hasText(data, modeText(type))) return {};
                receiveMode_ = type;
                answer_ = type;
                return {false, true};
            default:
                return {};
        }
    }

    Bytes answer() override {
        if (answer_ == kKey) {
            sendMode_ = kHeaders;
            active_ = true;
            sendChain_ = firstChain();
            return {kKey, 0, key_};
        }
        // Repeat the message of the server: unused bytes, then the name of the mode.
        const std::string_view text = modeText(answer_);
        Bytes message(kModeLength - text.size());
        fillBytes(message);
        message.insert(message.end(), text.begin(), text.end());
        encrypt(message);
        message.insert(message.begin(), answer_);
        sendMode_ = answer_;
        return message;
    }

    void send(Bytes& data) override {
        if (active_ && sendMode_ != kOff) encrypt(data);
        if (sendMode_ == kHeaders) data.insert(data.begin(), active_ ? kEncrypted : kPlain);
    }

private:
    static constexpr std::uint8_t kPlain = 0;
    static constexpr std::uint8_t kEncrypted = 1;
    static constexpr std::uint8_t kStart = 2;
    static constexpr std::uint8_t kKey = 4;
    static constexpr std::uint8_t kOff = 6;
    static constexpr std::uint8_t kPermanent = 7;
    static constexpr std::uint8_t kHeaders = 0;  ///< The mode in which each buffer has a header.
    static constexpr std::size_t kModeLength = 64;

    /** Get the value that mixes with the first byte. */
    std::uint8_t firstChain() const { return key_ | 0x43; }

    /**
     * Get the text at the end of a mode message.
     * @param mode  kOff or kPermanent.
     */
    static std::string_view modeText(std::uint8_t mode) {
        return mode == kOff ? "OffCrypt " : "PermCrypt";
    }

    /**
     * Tell if a message ends with a text.
     * @param data  The message. It must be longer than the text.
     * @param text  The text.
     */
    static bool hasText(const Bytes& data, std::string_view text) {
        return std::equal(text.rbegin(), text.rend(), data.rbegin());
    }

    /**
     * Remove the encryption.
     * @param data  The bytes.
     */
    void decrypt(Bytes& data) {
        for (std::uint8_t& byte : data) {
            const std::uint8_t encrypted = byte;
            byte = static_cast<std::uint8_t>(encrypted ^ key_ ^ receiveChain_);
            receiveChain_ = encrypted;
        }
    }

    /**
     * Add the encryption.
     * @param data  The bytes.
     */
    void encrypt(Bytes& data) {
        for (std::uint8_t& byte : data) {
            byte = static_cast<std::uint8_t>(byte ^ key_ ^ sendChain_);
            sendChain_ = byte;
        }
    }

    const std::uint8_t key_;
    std::uint8_t receiveMode_ = kHeaders;
    std::uint8_t receiveChain_ = 0;
    std::uint8_t answer_ = 0;  ///< The type of the next answer.
    std::uint8_t sendMode_ = kHeaders;
    std::uint8_t sendChain_ = 0;
    bool active_ = false;  ///< True after the client sent its key.
};

/** The compression. Only the server compresses its data. */
class Compression final : public Layer {
public:
    std::uint8_t identifier() const override { return kCompression; }

    Received receive(Bytes& data) override {
        constexpr int kCompressed = 1;
        constexpr int kReset = 2;
        constexpr int kStart = 4;
        const int header = removeHeader(data);
        if (header & (kReset | kStart)) expander_.reset();
        if (header & kCompressed) {
            Bytes expanded;
            expander_.expand(data, expanded);
            data = std::move(expanded);
        }
        return {!data.empty(), (header & kStart) != 0};
    }

    Bytes answer() override { return {4}; }

    void send(Bytes& data) override { data.insert(data.begin(), 0); }

private:
    Expander expander_;
};

}  // namespace

std::unique_ptr<Layer> makeBasicEncryption(std::optional<std::uint8_t> key) {
    return std::make_unique<BasicEncryption>(key);
}

std::unique_ptr<Layer> makeCompression() { return std::make_unique<Compression>(); }

}  // namespace solidvnc::ica
