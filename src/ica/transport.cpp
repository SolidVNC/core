// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// docs/ica.md describes the handshake.
#include "transport.h"

#include <algorithm>

#include "solidvnc/base/error.h"
#include "solidvnc/ica/framing.h"

namespace solidvnc::ica {
namespace {

/** The messages of the handshake. They have a length, but no buffer header. */
enum Setup : std::uint8_t {
    kRequest = 0,
    kClientModule = 1,
    kServerModule = 2,
    kAccept = 4,
};

constexpr std::size_t kSetupHeader = 3;

}  // namespace

Transport::Transport(std::unique_ptr<Stream> network)
    : network_(std::move(network)), reader_(*network_) {}

void Transport::exchangeGreetings() {
    if (!std::equal(kGreeting.begin(), kGreeting.end(), reader_.take(kGreeting.size()))) {
        throw ProtocolError("The other computer is not a Citrix server.");
    }
    network_->write(kGreeting);
}

void Transport::sendModules(const ClientDescription& client, Generation generation) {
    Bytes message;
    for (const Bytes& record : describeModules(client, generation)) {
        message.push_back(kClientModule);
        putNumber(message, static_cast<std::uint32_t>(record.size()), 2);
        message.insert(message.end(), record.begin(), record.end());
    }
    network_->write(message);
}

void Transport::open(const ClientDescription& client, std::optional<std::uint8_t> key) {
    constexpr int kMaxMessages = 64;
    std::vector<std::unique_ptr<Layer>> known;
    known.push_back(makeBasicEncryption(key));
    known.push_back(makeCompression());

    exchangeGreetings();
    for (int i = 0; i < kMaxMessages; ++i) {
        const std::uint8_t type = reader_.u8();
        if (type == kGreeting.front()) {
            // The server repeats its greeting until it gets the answer.
            reader_.skip(kGreeting.size() - 1);
            continue;
        }
        const std::uint16_t length = readU16(reader_.take(kSetupHeader - 1));
        const std::uint8_t* data = reader_.take(length);
        if (type == kRequest) {
            // Servers with the newer handshake also send a list of their functions.
            sendModules(client, length > 1 ? Generation::Modern : Generation::Classic);
        } else if (type == kServerModule) {
            constexpr std::size_t kIdentifier = 8;
            if (length <= kModuleClass) break;
            const bool last = data[kModuleIndex] == 0;
            if (data[kModuleClass] == static_cast<std::uint8_t>(ModuleClass::Protocol) &&
                length > kIdentifier) {
                // The records come from the outer layer to the inner one.
                for (auto& layer : known) {
                    if (!layer || layer->identifier() != data[kIdentifier]) continue;
                    encrypted_ = encrypted_ || layer->identifier() == kBasicEncryption;
                    layers_.push_back(std::move(layer));
                }
            }
            if (last) return;
        } else {
            throw UnsupportedError("The Citrix server uses a handshake that this client does not know.");
        }
    }
    throw ProtocolError("The handshake of the Citrix server is not correct.");
}

void Transport::start() {
    const std::scoped_lock lock(sendMutex_);
    network_->write(std::array<std::uint8_t, kSetupHeader>{kAccept, 0, 0});
}

std::size_t Transport::readSome(std::span<std::uint8_t> out) {
    while (position_ == data_.size()) receive();
    const std::size_t count = std::min(out.size(), data_.size() - position_);
    std::copy_n(data_.begin() + static_cast<std::ptrdiff_t>(position_), count, out.begin());
    position_ += count;
    return count;
}

void Transport::receive() {
    std::array<std::uint8_t, 2> header{};
    if (reader_.buffered() < header.size() && idle_) idle_();
    std::copy_n(reader_.take(header.size()), header.size(), header.begin());
    const std::size_t length = decodeHeader(header).length;
    const std::uint8_t* data = reader_.take(length);
    data_.assign(data, data + length);
    position_ = 0;
    for (std::size_t i = 0; i < layers_.size(); ++i) {
        const Layer::Received result = layers_[i]->receive(data_);
        if (result.needsAnswer) {
            const std::scoped_lock lock(sendMutex_);
            write(layers_[i]->answer(), i);
        }
        if (!result.hasData) return data_.clear();
    }
}

void Transport::send(Bytes commands) {
    const std::scoped_lock lock(sendMutex_);
    write(std::move(commands), layers_.size());
}

void Transport::write(Bytes data, std::size_t count) {
    while (count > 0) layers_[--count]->send(data);
    const auto header = encodeHeader({static_cast<std::uint16_t>(data.size()), Priority::High});
    data.insert(data.begin(), header.begin(), header.end());
    network_->write(data);
}

}  // namespace solidvnc::ica
