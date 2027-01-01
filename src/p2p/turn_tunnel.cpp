// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "turn_tunnel.h"

#include <array>

#include "solidvnc/base/error.h"
#include "solidvnc/tls/tls_stream.h"

namespace solidvnc::p2p {
namespace {

constexpr std::size_t kStunHeader = 20, kChannelHeader = 4;
constexpr std::size_t kMaxFrame = 4096;            ///< All packets of this library are smaller.
constexpr std::size_t kMaxOutput = 128 * 1024;     ///< More data would only make the delay longer.
constexpr std::size_t kMaxInput = 1024 * 1024;
constexpr auto kConnectTime = std::chrono::seconds(10);

/**
 * Get the size with the padding that TCP needs.
 * @param size  The size.
 */
constexpr std::size_t padded(std::size_t size) { return (size + 3) / 4 * 4; }

}  // namespace

std::optional<Bytes> TurnFrames::next() {
    const ByteView data = ByteView(buffer_).subspan(start_);
    if (data.size() >= kChannelHeader) {
        const std::size_t size = static_cast<std::size_t>(data[2] << 8 | data[3]);
        // The first two bits are 00 for a STUN message and 01 for the data of a channel.
        const bool stun = data[0] < 0x40;
        const std::size_t whole = stun ? kStunHeader + size : kChannelHeader + size;
        if (data[0] >= 0x80 || whole > kMaxFrame) throw ProtocolError("The relay server sent an incorrect packet.");
        if (data.size() >= padded(whole)) {
            start_ += padded(whole);
            return Bytes(data.begin(), data.begin() + static_cast<std::ptrdiff_t>(whole));
        }
    }
    buffer_.erase(buffer_.begin(), buffer_.begin() + static_cast<std::ptrdiff_t>(start_));
    start_ = 0;
    return std::nullopt;
}

TurnTunnel::TurnTunnel(Endpoint server, bool encrypted, std::function<void()> onPacket)
    : server_(std::move(server)), encrypted_(encrypted), onPacket_(std::move(onPacket)), thread_([this] { read(); }) {}

TurnTunnel::~TurnTunnel() {
    stop();
    thread_.join();
}

void TurnTunnel::stop() noexcept {
    stopped_ = true;
    const std::scoped_lock lock(mutex_);
    if (tcp_) tcp_->shutdown();
    changed_.notify_all();
}

void TurnTunnel::send(ByteView packet) {
    const std::scoped_lock lock(mutex_);
    if (stopped_ || outputSize_ + packet.size() > kMaxOutput) return;
    Bytes& data = output_.emplace_back(packet.begin(), packet.end());
    data.resize(padded(data.size()));
    outputSize_ += data.size();
    changed_.notify_all();
}

std::optional<Bytes> TurnTunnel::receive() {
    const std::scoped_lock lock(mutex_);
    if (input_.empty()) return std::nullopt;
    Bytes packet = std::move(input_.front());
    input_.pop_front();
    inputSize_ -= packet.size();
    changed_.notify_all();
    return packet;
}

void TurnTunnel::read() {
    std::unique_ptr<tls::TlsStream> encrypted;
    std::thread writer;
    try {
        auto tcp = TcpStream::connect(server_, kConnectTime, &stopped_);
        {
            const std::scoped_lock lock(mutex_);
            tcp_ = std::move(tcp);
            if (stopped_) return;
        }
        // The identity of the server is not important: the password protects
        // the requests, and the data has an encryption of its own.
        if (encrypted_) encrypted = tls::TlsStream::connect(*tcp_, {});
        Stream& stream = encrypted ? static_cast<Stream&>(*encrypted) : *tcp_;
        writer = std::thread([&] { write(stream); });
        TurnFrames frames;
        std::array<std::uint8_t, 16 * 1024> data;
        while (const std::size_t size = stream.readSome(data)) {
            frames.add(std::span(data).first(size));
            std::unique_lock lock(mutex_);
            changed_.wait(lock, [&] { return stopped_ || inputSize_ < kMaxInput; });
            const bool wasEmpty = input_.empty();
            while (auto packet = frames.next()) {
                inputSize_ += packet->size();
                input_.push_back(std::move(*packet));
            }
            const bool tell = wasEmpty && !input_.empty();
            lock.unlock();
            if (tell) onPacket_();
        }
    } catch (const Error&) {
        // PathFinder sees that no answer comes.
    }
    stop();
    if (writer.joinable()) writer.join();
}

void TurnTunnel::write(Stream& out) {
    Bytes data;
    for (;;) {
        {
            std::unique_lock lock(mutex_);
            changed_.wait(lock, [&] { return stopped_ || !output_.empty(); });
            if (stopped_) return;
            // One write for all packets is faster than many small ones.
            data.clear();
            for (const Bytes& packet : output_) data.insert(data.end(), packet.begin(), packet.end());
            output_.clear();
            outputSize_ = 0;
        }
        try {
            out.write(data);
        } catch (const Error&) {
            return stop();
        }
    }
}

}  // namespace solidvnc::p2p
