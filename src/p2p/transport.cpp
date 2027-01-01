// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "transport.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace solidvnc::p2p {
namespace {

using std::chrono::duration_cast;
using std::chrono::microseconds;
using std::chrono::milliseconds;

// The bits of the first byte.
constexpr std::uint8_t kHasData = 1, kHasEnd = 2, kHasAnswer = 4;

constexpr std::size_t kNumberSize = 4, kOffsetSize = 6, kDelaySize = 2;
constexpr std::size_t kMaxRanges = 16;

/** The largest number of parts that wait for an earlier one. */
constexpr std::size_t kMaxEarly = 8192;

/** One unit of the delay in an answer. */
constexpr auto kDelayUnit = microseconds(16);

constexpr auto kMaxDelay = milliseconds(20);     ///< The longest time before an answer.
constexpr auto kFirstRtt = milliseconds(300);    ///< The time for an answer before the first measurement.
constexpr auto kMinTimeout = milliseconds(10);
constexpr auto kMaxTimeout = milliseconds(5000);
constexpr auto kBurst = milliseconds(4);         ///< The time that the sender can be late without a loss of speed.
constexpr std::uint64_t kMaxReorder = 1000;
constexpr std::size_t kMaxLost = 2000;

/**
 * Add a number with the largest byte first.
 * @param out    The destination.
 * @param value  The number.
 * @param size   The number of bytes.
 */
void put(std::vector<std::uint8_t>& out, std::uint64_t value, std::size_t size) {
    for (std::size_t i = size; i-- > 0;) out.push_back(static_cast<std::uint8_t>(value >> 8 * i));
}

/** Reads the values of a packet. */
class PacketReader {
public:
    /**
     * Keep the data.
     * @param data  The packet.
     */
    explicit PacketReader(std::span<const std::uint8_t> data) : data_(data) {}

    /**
     * Read a number with the largest byte first.
     * @param size  The number of bytes.
     */
    std::uint64_t number(std::size_t size) {
        std::uint64_t value = 0;
        for (const std::uint8_t byte : bytes(size)) value = value << 8 | byte;
        return value;
    }

    /**
     * Read bytes.
     * @param size  The number. If the packet is too short, the result is empty and good() is false.
     */
    std::span<const std::uint8_t> bytes(std::size_t size) {
        if (size > data_.size()) good_ = false;
        if (!good_) return {};
        const auto result = data_.first(size);
        data_ = data_.subspan(size);
        return result;
    }

    std::span<const std::uint8_t> rest() { return bytes(data_.size()); }
    bool good() const noexcept { return good_; }

private:
    std::span<const std::uint8_t> data_;
    bool good_ = true;
};

/**
 * Get the full number of a packet.
 * @param value    The low 32 bits.
 * @param nearest  A number that is near the result.
 */
std::uint64_t expand(std::uint64_t value, std::uint64_t nearest) {
    constexpr std::uint64_t kHalf = std::uint64_t{1} << 31;
    std::uint64_t result = (nearest & ~std::uint64_t{0xFFFFFFFF}) | value;
    if (result + kHalf < nearest) result += 2 * kHalf;
    else if (result > nearest + kHalf && result >= 2 * kHalf) result -= 2 * kHalf;
    return result;
}

}  // namespace

void ByteQueue::append(std::span<const std::uint8_t> data) {
    if (size_ + data.size() > ring_.size()) {
        std::vector<std::uint8_t> larger(std::bit_ceil(std::max<std::size_t>(size_ + data.size(), 16 * 1024)));
        copy(0, std::span(larger).first(size_));
        ring_ = std::move(larger);
        start_ = 0;
    }
    const std::size_t end = (start_ + size_) & (ring_.size() - 1);
    const std::size_t first = std::min(data.size(), ring_.size() - end);
    std::copy_n(data.data(), first, ring_.data() + end);
    std::copy(data.begin() + static_cast<std::ptrdiff_t>(first), data.end(), ring_.begin());
    size_ += data.size();
}

void ByteQueue::copy(std::size_t position, std::span<std::uint8_t> out) const {
    if (out.empty()) return;
    const std::size_t begin = (start_ + position) & (ring_.size() - 1);
    const std::size_t first = std::min(out.size(), ring_.size() - begin);
    std::copy_n(ring_.data() + begin, first, out.data());
    std::copy_n(ring_.data(), out.size() - first, out.data() + first);
}

void ByteQueue::drop(std::size_t count) {
    size_ -= count;
    start_ = size_ == 0 ? 0 : (start_ + count) & (ring_.size() - 1);
}

Transport::Transport(const Token& own, const Token& other, std::unique_ptr<CongestionControl> control)
    : own_(own), other_(other), control_(std::move(control)) {}

std::size_t Transport::write(std::span<const std::uint8_t> data) {
    if (finished_) return 0;
    data = data.first(std::min(data.size(), kBuffer - std::min(kBuffer, output_.size())));
    output_.append(data);
    return data.size();
}

std::size_t Transport::read(std::span<std::uint8_t> out) {
    out = out.first(std::min(out.size(), received_.size()));
    received_.copy(0, out);
    received_.drop(out.size());
    readOffset_ += out.size();
    // Tell the other side about the new space before it must stop.
    if (readOffset_ + kBuffer - announced_ > kBuffer / 4) answerTime_ = Time{};
    return out.size();
}

bool Transport::receive(std::span<const std::uint8_t> packet, Time now) {
    PacketReader in(packet);
    const auto flags = static_cast<std::uint8_t>(in.number(1));
    const auto token = in.bytes(own_.size());
    const std::uint64_t number = expand(in.number(kNumberSize), ranges_.empty() ? 0 : ranges_.front().last);
    if (!in.good() || (flags & 0xF0) != kTransportPacket || !std::ranges::equal(token, own_)) return false;

    if ((flags & kHasAnswer) != 0) {
        const std::uint64_t allowed = in.number(kOffsetSize);
        const Duration delay = in.number(kDelaySize) * kDelayUnit;
        std::array<Range, kMaxRanges> ranges;
        const std::size_t count = in.number(1);
        if (count > kMaxRanges) return false;
        for (std::size_t i = 0; i < count; ++i) {
            const std::uint64_t first = in.number(kNumberSize), last = in.number(kNumberSize);
            ranges[i] = {expand(first, largestAcknowledged_), expand(last, largestAcknowledged_)};
            // The other side cannot have a packet that does not exist.
            if (ranges[i].last >= nextNumber_ || ranges[i].first > ranges[i].last) return false;
        }
        if (!in.good()) return false;
        allowed_ = std::max(allowed_, allowed);
        acknowledge(std::span(ranges).first(count), delay, now);
    }
    lastReceived_ = now;
    if ((flags & kHasData) == 0) return true;

    const std::uint64_t offset = in.number(kOffsetSize);
    const auto data = in.rest();
    if (!in.good() || offset + data.size() > readOffset_ + kBuffer) return true;
    // Many small parts need much more memory than their data.
    if (offset > receivedOffset_ && early_.size() >= kMaxEarly) return true;
    if (!remember(number)) {
        // The answer was lost, or the other side did not wait for it.
        answerTime_ = std::min<Time>(answerTime_, now + kMaxDelay / 4);
        return true;
    }
    if ((flags & kHasEnd) != 0) end_ = offset + data.size();
    store(offset, data);
    newestTime_ = now;
    ++unanswered_;
    // An answer for a missing packet must be fast. Other answers can wait for a second packet.
    const bool gap = ranges_.size() > 1 || ranges_.front().last != number;
    const Time answer = unanswered_ >= 2 || gap || (flags & kHasEnd) != 0 ? now : now + kMaxDelay;
    answerTime_ = std::min(answerTime_, answer);
    return true;
}

bool Transport::remember(std::uint64_t number) {
    std::size_t i = 0;
    while (i < ranges_.size() && ranges_[i].first > number) ++i;
    if (i < ranges_.size() && ranges_[i].last >= number) return false;
    // A very old number can be a copy of a packet that the list does not have any more.
    if (i == ranges_.size() && ranges_.size() >= 4 * kMaxRanges) return false;
    const bool joinsNext = i > 0 && ranges_[i - 1].first == number + 1;
    const bool joinsLast = i < ranges_.size() && ranges_[i].last + 1 == number;
    if (joinsNext && joinsLast) {
        ranges_[i].last = ranges_[i - 1].last;
        ranges_.erase(ranges_.begin() + static_cast<std::ptrdiff_t>(i) - 1);
    } else if (joinsNext) {
        ranges_[i - 1].first = number;
    } else if (joinsLast) {
        ranges_[i].last = number;
    } else {
        ranges_.insert(ranges_.begin() + static_cast<std::ptrdiff_t>(i), {number, number});
        if (ranges_.size() > 4 * kMaxRanges) ranges_.pop_back();
    }
    return true;
}

void Transport::store(std::uint64_t offset, std::span<const std::uint8_t> data) {
    const auto append = [this](std::uint64_t at, std::span<const std::uint8_t> bytes) {
        if (at + bytes.size() <= receivedOffset_) return;
        bytes = bytes.subspan(static_cast<std::size_t>(receivedOffset_ - at));
        received_.append(bytes);
        receivedOffset_ += bytes.size();
    };
    if (offset > receivedOffset_) {
        auto& slot = early_[offset];
        if (slot.size() < data.size()) slot.assign(data.begin(), data.end());
        return;
    }
    append(offset, data);
    while (!early_.empty() && early_.begin()->first <= receivedOffset_) {
        append(early_.begin()->first, early_.begin()->second);
        early_.erase(early_.begin());
    }
}

void Transport::acknowledge(std::span<const Range> ranges, Duration delay, Time now) {
    AckSample sample;
    sample.now = now;
    std::optional<Sent> newest;
    std::uint64_t newestNumber = 0;
    if (!lost_.empty()) findLate(ranges);
    for (const Range& range : ranges) {
        auto item = inFlight_.lower_bound(range.first);
        while (item != inFlight_.end() && item->first <= range.last) {
            const Sent& sent = item->second;
            if (!newest || item->first > newestNumber) {
                newest = sent;
                newestNumber = item->first;
            }
            sample.bytes += sent.bytes;
            bytesInFlight_ -= sent.bytes;
            complete(sent.part);
            item = inFlight_.erase(item);
        }
    }
    if (!newest) return;
    silences_ = 0;
    delivered_ += sample.bytes;
    if (newestNumber >= largestAcknowledged_) {
        largestAcknowledged_ = newestNumber;
        lastRtt_ = now - newest->time;
        // The delay of the other side is not a part of the network. Do not believe an impossible value.
        if (smoothRtt_ > Duration{} && lastRtt_ - delay >= smoothRtt_ / 2) lastRtt_ -= delay;
        sample.rtt = lastRtt_;
        if (smoothRtt_ == Duration{}) {
            smoothRtt_ = lastRtt_;
            rttVariation_ = lastRtt_ / 2;
        } else {
            rttVariation_ = (3 * rttVariation_ + std::chrono::abs(smoothRtt_ - lastRtt_)) / 4;
            smoothRtt_ = (7 * smoothRtt_ + lastRtt_) / 8;
        }
    }
    const Duration interval = std::max(newest->time - newest->sampleStart, now - newest->deliveredTime);
    if (interval > Duration{}) {
        sample.rate = static_cast<double>(delivered_ - newest->delivered) / std::chrono::duration<double>(interval).count();
    }
    sample.limited = newest->limited;
    sample.inFlight = bytesInFlight_;
    if (newestNumber >= roundEnd_) {
        sample.roundEnded = true;
        roundEnd_ = nextNumber_;
    }
    sampleStart_ = newest->time;
    deliveredTime_ = now;
    if (delivered_ > limitedUntil_) limitedUntil_ = 0;
    findLost(now);
    control_->onAck(sample);
}

void Transport::complete(const Part& part) {
    if (part.end) endAcknowledged_ = true;
    std::uint64_t first = part.offset, last = part.offset + part.size;
    if (last <= base_ || part.size == 0) return;
    auto item = completed_.upper_bound(first);
    if (item != completed_.begin() && std::prev(item)->second >= first) --item;
    while (item != completed_.end() && item->first <= last) {
        first = std::min(first, item->first);
        last = std::max(last, item->second);
        item = completed_.erase(item);
    }
    if (first > base_) {
        completed_[first] = last;
        return;
    }
    output_.drop(static_cast<std::size_t>(last - base_));
    base_ = last;
}

void Transport::findLate(std::span<const Range> ranges) {
    for (const Range& range : ranges) {
        const auto first = std::ranges::lower_bound(lost_, range.first);
        const auto last = std::upper_bound(first, lost_.end(), range.last);
        if (first == last) continue;
        reorder_ = std::min(kMaxReorder, std::max(reorder_, largestAcknowledged_ - *first + 1));
        lost_.erase(first, last);
    }
}

void Transport::findLost(Time now) {
    lossTime_ = Time::max();
    if (inFlight_.empty()) return;
    const Duration limit = std::max<Duration>(std::max(smoothRtt_, lastRtt_) * 9 / 8, milliseconds(1));
    const std::size_t before = bytesInFlight_;
    std::size_t lost = 0;
    Time lastLost{};
    for (auto item = inFlight_.begin(); item != inFlight_.end() && item->first < largestAcknowledged_;) {
        const Sent& sent = item->second;
        if (item->first + reorder_ > largestAcknowledged_ && sent.time + limit > now) {
            lossTime_ = std::min(lossTime_, sent.time + limit);
            ++item;
            continue;
        }
        lost += sent.bytes;
        lastLost = std::max(lastLost, sent.time);
        bytesInFlight_ -= sent.bytes;
        repeat(sent);
        lost_.push_back(item->first);
        if (lost_.size() > kMaxLost) lost_.pop_front();
        item = inFlight_.erase(item);
    }
    if (lost > 0) control_->onLoss(now, lastLost, lost, before);
}

void Transport::repeat(const Sent& sent) {
    if (sent.part.size > 0 || (sent.part.end && !endAcknowledged_)) repeats_.push_back(sent.part);
}

bool Transport::hasPart() const {
    return !repeats_.empty() || (nextOffset_ < base_ + output_.size() && nextOffset_ < allowed_) ||
           (finished_ && !endSent_ && nextOffset_ == base_ + output_.size());
}

std::optional<Transport::Part> Transport::nextPart(std::size_t space) {
    const std::uint64_t end = base_ + output_.size();
    while (!repeats_.empty()) {
        Part part = repeats_.front();
        repeats_.pop_front();
        // The other side can have a part of it from a different packet.
        if (part.offset < base_) {
            const std::uint64_t known = std::min<std::uint64_t>(part.size, base_ - part.offset);
            part.offset += known;
            part.size -= static_cast<std::size_t>(known);
        }
        auto item = completed_.upper_bound(part.offset);
        if (item != completed_.begin() && std::prev(item)->second >= part.offset + part.size) part.size = 0;
        if (part.size == 0 && (!part.end || endAcknowledged_)) continue;
        if (part.size > space) {
            repeats_.push_front({part.offset + space, part.size - space, part.end});
            part.size = space;
            part.end = false;
        }
        return part;
    }
    Part part{nextOffset_};
    part.size = static_cast<std::size_t>(std::min<std::uint64_t>(std::min(end, std::max(allowed_, nextOffset_)) - nextOffset_, space));
    nextOffset_ += part.size;
    if (finished_ && !endSent_ && nextOffset_ == end) endSent_ = part.end = true;
    if (part.size == 0 && !part.end) return std::nullopt;
    return part;
}

Duration Transport::probeTimeout() const {
    if (smoothRtt_ == Duration{}) return kFirstRtt * (1 << std::min(silences_, 4));
    const Duration usual = smoothRtt_ + std::max<Duration>(4 * rttVariation_, kMinTimeout) + kMaxDelay;
    return std::min<Duration>(usual * (1 << std::min(silences_, 8)), kMaxTimeout);
}

bool Transport::nextPacket(std::vector<std::uint8_t>& packet, Time now) {
    if (now >= lossTime_) findLost(now);
    const bool blocked = !hasPart() && nextOffset_ < base_ + output_.size();
    if ((!inFlight_.empty() || blocked) && now >= lastSent_ + probeTimeout()) {
        // Repeat the oldest data. The answer then shows what the other side does not have.
        if (!inFlight_.empty()) repeat(inFlight_.begin()->second);
        probes_ = 2;
        if (++silences_ == 3) control_->onSilence();
        lastSent_ = now;
    }

    const bool room = bytesInFlight_ == 0 || bytesInFlight_ + kMaxPacket <= control_->window();
    const bool sendsData = probes_ > 0 || (room && now >= nextPacing_ && hasPart());
    const bool sendsAnswer = now >= answerTime_ || (sendsData && unanswered_ > 0);
    if (!sendsData && !sendsAnswer) return false;

    packet.clear();
    packet.push_back(kTransportPacket);
    packet.insert(packet.end(), other_.begin(), other_.end());
    put(packet, nextNumber_, kNumberSize);
    if (sendsAnswer) {
        packet[0] |= kHasAnswer;
        announced_ = readOffset_ + kBuffer;
        const auto delay = unanswered_ > 0 ? duration_cast<microseconds>(now - newestTime_) / kDelayUnit : 0;
        const std::size_t count = std::min(ranges_.size(), kMaxRanges);
        put(packet, announced_, kOffsetSize);
        put(packet, static_cast<std::uint64_t>(std::clamp<long long>(delay, 0, 0xFFFF)), kDelaySize);
        put(packet, count, 1);
        for (std::size_t i = 0; i < count; ++i) {
            put(packet, ranges_[i].first, kNumberSize);
            put(packet, ranges_[i].last, kNumberSize);
        }
        unanswered_ = 0;
        answerTime_ = Time::max();
    }
    // A packet with only an answer gets no answer, thus it does not use a number.
    if (!sendsData) return true;

    const Part part = nextPart(kMaxPacket - packet.size() - kOffsetSize).value_or(Part{nextOffset_});
    packet[0] |= static_cast<std::uint8_t>(kHasData | (part.end ? kHasEnd : 0));
    put(packet, part.offset, kOffsetSize);
    const std::size_t header = packet.size();
    packet.resize(header + part.size);
    if (part.size > 0) output_.copy(static_cast<std::size_t>(part.offset - base_), std::span(packet).subspan(header));

    if (bytesInFlight_ == 0) sampleStart_ = deliveredTime_ = now;
    Sent sent{part, packet.size(), now, delivered_, deliveredTime_, sampleStart_, limitedUntil_ != 0};
    bytesInFlight_ += sent.bytes;
    inFlight_.emplace_hint(inFlight_.end(), nextNumber_++, sent);
    lastSent_ = now;
    if (probes_ > 0) --probes_;
    const auto time = std::chrono::duration<double>(static_cast<double>(packet.size()) / std::max(1.0, control_->pacingRate()));
    nextPacing_ = std::max(nextPacing_, now - Duration(kBurst)) + duration_cast<Duration>(time);
    if (!hasPart() && bytesInFlight_ < control_->window()) limitedUntil_ = std::max<std::uint64_t>(1, delivered_ + bytesInFlight_);
    return true;
}

Time Transport::nextTime() const {
    Time time = std::min(answerTime_, lossTime_);
    const bool blocked = !hasPart() && nextOffset_ < base_ + output_.size();
    if (!inFlight_.empty() || blocked) time = std::min(time, lastSent_ + probeTimeout());
    const bool room = bytesInFlight_ == 0 || bytesInFlight_ + kMaxPacket <= control_->window();
    if (probes_ > 0) time = Time{};
    else if (hasPart() && room) time = std::min(time, nextPacing_);
    return time;
}

}  // namespace solidvnc::p2p
