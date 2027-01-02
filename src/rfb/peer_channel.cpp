// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "peer_channel.h"

#include <algorithm>
#include <string>
#include <utility>

#include "messages.h"
#include "peer_text.h"
#include "solidvnc/base/error.h"

namespace solidvnc::rfb {
namespace {

constexpr std::uint8_t kFeatures = 1;     ///< The type of the Features message.
constexpr std::uint8_t kRecording = 2;    ///< The type of the Recording message.
constexpr std::uint8_t kNetworkCards = 3; ///< The type of the Network cards message.
constexpr std::uint8_t kChatMessage = 1;  ///< The type of a chat message.
constexpr std::uint8_t kPrinter = 1;      ///< The type of a Printer message.

/** The position of Feature::Chat, which is the first bit in the Features message. */
constexpr int kFeatureShift = 2;
static_assert(static_cast<std::uint32_t>(Feature::Chat) == 1U << kFeatureShift);

/** The bits of a Printer message. */
enum PrinterFlag : std::uint8_t { kPdf = 1, kXps = 2, kColor = 4, kTwoSides = 8 };

/** Stop because a message does not have all of its values. */
[[noreturn]] void failTooShort() {
    throw ProtocolError("A message of the SolidVNC channel is too short.");
}

}  // namespace

void PeerChannel::start() {
    const std::scoped_lock lock(mutex_);
    if (std::exchange(started_, true)) return;
    putFeatures();
    if (recording_) putRecording();
    if (!cards_.empty()) putNetworkCards();
}

void PeerChannel::permit(Feature permitted) {
    permitted = permitted & kPeerFeatures;
    {
        const std::scoped_lock lock(mutex_);
        if (std::exchange(permitted_, permitted) == permitted) return;
        // The other side must know the permissions before it gets a printer.
        if (started_) putFeatures();
        updateFeatures();
    }
    files_.close();
    send_();
}

void PeerChannel::close() {
    {
        const std::scoped_lock lock(mutex_);
        other_ = Feature::None;
        updateFeatures();
        started_ = false;
    }
    files_.clear();
    const std::scoped_lock lock(mutex_);
    output_.clear();
    parts_.clear();
}

bool PeerChannel::sendChat(std::string_view text, std::string_view sender) {
    if (text.empty() || text.size() > kMaxChat || sender.size() > 0xFF) return false;
    {
        const std::scoped_lock lock(mutex_);
        if (!has(inUse_, Feature::Chat)) return false;
        put(Part::Chat, ByteWriter().u8(kChatMessage).u8(static_cast<std::uint8_t>(sender.size()))
                            .text(sender).text(text));
    }
    send_();
    return true;
}

RecordingNotice PeerChannel::announceRecording(bool on) {
    {
        const std::scoped_lock lock(mutex_);
        if (on && started_ && side_ == PeerSide::Client && !has(inUse_, Feature::Recording)) {
            return RecordingNotice::NotPermitted;
        }
        const bool changed = std::exchange(recording_, on) != on;
        // start() sends the message if the channel starts later.
        if (!started_) return RecordingNotice::CannotTell;
        if (!changed) return RecordingNotice::Told;
        putRecording();
    }
    send_();
    return RecordingNotice::Told;
}

void PeerChannel::setPrinter(Printer printer) {
    // The message has 16 bits for each of these values.
    const auto limit = [](int value) { return std::clamp(value, 0, 0xFFFF); };
    printer.dpi = limit(printer.dpi);
    printer.paperWidth = limit(printer.paperWidth);
    printer.paperHeight = limit(printer.paperHeight);
    {
        const std::scoped_lock lock(mutex_);
        if (printer_ == printer) return;
        printer_ = std::move(printer);
        if (!has(inUse_, Feature::Printing)) return;
        putPrinter();
    }
    send_();
}

void PeerChannel::setNetworkCards(std::vector<NetworkCard> cards) {
    if (cards.size() > kMaxNetworkCards) cards.resize(kMaxNetworkCards);
    {
        const std::scoped_lock lock(mutex_);
        if (std::exchange(cards_, cards) == cards || !started_) return;
        putNetworkCards();
    }
    send_();
}

bool PeerChannel::canPrint(PrintFormat format) const {
    const std::scoped_lock lock(mutex_);
    return printer_.accepts(format);
}

bool PeerChannel::sendSound(const SoundFormat& format, std::span<const std::int16_t> samples) {
    {
        const std::scoped_lock lock(mutex_);
        if (side_ != PeerSide::Server || !has(inUse_, Feature::Sound)) return false;
        if (!sound_.put(format, samples)) return false;
    }
    send_();
    return true;
}

bool PeerChannel::updateFeatures() {
    const Feature now = permitted_ & other_;
    const Feature before = inUse_.exchange(now);
    // The client does not keep a format that came while the sound was not in use.
    if (has(now, Feature::Sound) != has(before, Feature::Sound)) sound_.restart();
    if (side_ == PeerSide::Client && has(now, Feature::Printing) && !has(before, Feature::Printing)) {
        putPrinter();
    }
    return now != before;
}

bool PeerChannel::hasOutput() const {
    const std::scoped_lock lock(mutex_);
    return !output_.empty() || !sound_.empty() || !parts_.empty();
}

bool PeerChannel::take(ByteWriter& out) {
    if (takeMessage(out)) return true;
    const std::scoped_lock lock(mutex_);
    if (parts_.empty()) return false;
    out = std::move(parts_.front().message);
    parts_.pop_front();
    return true;
}

bool PeerChannel::takeMessage(ByteWriter& out) {
    const std::scoped_lock lock(mutex_);
    if (output_.empty() && !sound_.empty()) {
        ByteWriter data;
        sound_.take(data);
        put(Part::Sound, data);
    }
    if (output_.empty()) return false;
    out = std::move(output_.front());
    output_.pop_front();
    return true;
}

void PeerChannel::put(Part part, const ByteWriter& data) {
    output_.push_back(makeMessage(part, data));
}

ByteWriter PeerChannel::makeMessage(Part part, const ByteWriter& data) {
    return std::move(ByteWriter().u8(kPeerMessage).u8(static_cast<std::uint8_t>(part))
                         .u16(static_cast<std::uint16_t>(data.size())).bytes(data.data()));
}

void PeerChannel::sendFileMessage(const ByteWriter& message) {
    const std::scoped_lock lock(mutex_);
    put(Part::Files, message);
}

void PeerChannel::sendFilePart(FileId id, const ByteWriter& message) {
    const std::scoped_lock lock(mutex_);
    parts_.push_back({id, makeMessage(Part::Files, message)});
}

void PeerChannel::removeFileParts(FileId id) {
    const std::scoped_lock lock(mutex_);
    std::erase_if(parts_, [id](const FilePart& part) { return part.id == id; });
}

void PeerChannel::putFeatures() {
    put(Part::Control, ByteWriter().u8(kFeatures)
                           .u32(static_cast<std::uint32_t>(permitted_) >> kFeatureShift));
}

void PeerChannel::putRecording() {
    put(Part::Control, ByteWriter().u8(kRecording).u8(recording_ ? 1 : 0));
}

void PeerChannel::putNetworkCards() {
    ByteWriter data;
    data.u8(kNetworkCards).u8(static_cast<std::uint8_t>(cards_.size()));
    for (const NetworkCard& card : cards_) data.bytes(card.address).bytes(card.broadcast);
    put(Part::Control, data);
}

void PeerChannel::putPrinter() {
    const auto flags = (printer_.pdf ? kPdf : 0) | (printer_.xps ? kXps : 0) | (printer_.color ? kColor : 0) |
                       (printer_.twoSides ? kTwoSides : 0);
    ByteWriter data;
    data.u8(kPrinter).u8(static_cast<std::uint8_t>(flags));
    for (const int value : {printer_.dpi, printer_.paperWidth, printer_.paperHeight}) {
        data.u16(static_cast<std::uint16_t>(value));
    }
    put(Part::Print, data.text(std::string_view(printer_.name).substr(0, kMaxPrinterName)));
}

void PeerChannel::read(ByteReader& reader) {
    const std::uint8_t part = reader.u8();
    const std::uint16_t size = reader.u16();
    static_assert(ByteReader::kDefaultCapacity >= 0xFFFF);
    std::span<const std::uint8_t> data(reader.take(size), size);
    if (data.empty()) return;
    const std::uint8_t type = data[0];
    data = data.subspan(1);
    // A newer version can have more parts and more types.
    switch (static_cast<Part>(part)) {
        case Part::Control:
            if (type == kFeatures) readFeatures(data);
            if (type == kRecording) readRecording(data);
            if (type == kNetworkCards && side_ == PeerSide::Client) readNetworkCards(data);
            break;
        case Part::Chat:
            if (type == kChatMessage && has(features(), Feature::Chat)) readChat(data);
            break;
        case Part::Files:
            files_.read(type, data);
            break;
        case Part::Sound:
            if (side_ == PeerSide::Client && has(features(), Feature::Sound)) {
                soundReader_.read(type, data, listener_);
            }
            break;
        case Part::Print:
            if (type == kPrinter && side_ == PeerSide::Server && has(features(), Feature::Printing)) {
                readPrinter(data);
            }
            break;
    }
}

void PeerChannel::readFeatures(std::span<const std::uint8_t> data) {
    if (data.size() < 4) failTooShort();
    const auto bits = static_cast<std::uint32_t>(readNumber(data.first(4)));
    start();
    bool changed = false;
    {
        const std::scoped_lock lock(mutex_);
        other_ = static_cast<Feature>(bits << kFeatureShift) & kPeerFeatures;
        changed = updateFeatures();
    }
    for (const FileId id : files_.close()) listener_.onFileStopped(id, FileStop::Refused);
    if (changed) listener_.onFeaturesChanged();
}

void PeerChannel::readRecording(std::span<const std::uint8_t> data) {
    if (data.empty()) failTooShort();
    const bool on = data[0] != 0;
    if (std::exchange(otherRecording_, on) != on) listener_.onRecordingChanged(on);
}

void PeerChannel::readNetworkCards(std::span<const std::uint8_t> data) {
    constexpr std::size_t kSize = sizeof(NetworkCard::address) + sizeof(NetworkCard::broadcast);
    if (data.empty() || data.size() < 1 + data[0] * kSize) failTooShort();
    std::vector<NetworkCard> cards(std::min<std::size_t>(data[0], kMaxNetworkCards));
    auto position = data.begin() + 1;
    for (NetworkCard& card : cards) {
        position = std::ranges::copy_n(position, std::ssize(card.address), card.address.begin()).in;
        position = std::ranges::copy_n(position, std::ssize(card.broadcast), card.broadcast.begin()).in;
    }
    listener_.onNetworkCards(cards);
}

void PeerChannel::readPrinter(std::span<const std::uint8_t> data) {
    if (data.size() < 7) failTooShort();
    const auto number = [&](std::size_t position) {
        return static_cast<int>(readNumber(data.subspan(position, 2)));
    };
    Printer printer;
    printer.name = readText(data.subspan(7, std::min(data.size() - 7, kMaxPrinterName)));
    printer.pdf = (data[0] & kPdf) != 0;
    printer.xps = (data[0] & kXps) != 0;
    printer.color = (data[0] & kColor) != 0;
    printer.twoSides = (data[0] & kTwoSides) != 0;
    printer.dpi = number(1);
    printer.paperWidth = number(3);
    printer.paperHeight = number(5);
    {
        const std::scoped_lock lock(mutex_);
        if (printer_ == printer) return;
        printer_ = printer;
    }
    listener_.onPrinterChanged(printer);
}

void PeerChannel::readChat(std::span<const std::uint8_t> data) {
    if (data.empty() || data.size() < data[0] + std::size_t{2}) failTooShort();
    const std::size_t nameSize = data[0];
    const std::string text = readText(data.subspan(1 + nameSize));
    listener_.onChat(text, side_ == PeerSide::Client ? readText(data.subspan(1, nameSize))
                                                     : std::string());
}

}  // namespace solidvnc::rfb
