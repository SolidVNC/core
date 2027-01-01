// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "ica_server.h"

#include <algorithm>

#include "solidvnc/ica/framing.h"

namespace solidvnc::test {

using ica::Bytes;
using ica::putNumber;

// --- Drawing commands ---

DrawScript& DrawScript::bytes(std::initializer_list<int> values) {
    for (const int value : values) data_.push_back(static_cast<std::uint8_t>(value));
    return *this;
}

DrawScript& DrawScript::bytes(std::span<const std::uint8_t> values) {
    data_.insert(data_.end(), values.begin(), values.end());
    return *this;
}

DrawScript& DrawScript::number(std::uint32_t value, int count) {
    putNumber(data_, value, count);
    return *this;
}

DrawScript& DrawScript::pair(int first, int second) {
    return bytes({first, second, (second >> 8 & 0xF) | (first >> 4 & 0xF0)});
}

DrawScript& DrawScript::area(const Rect& area) {
    constexpr int kFullSize = 7;
    const int value = kFullSize << 21 | area.x << 10 | area.y;
    return number(static_cast<std::uint32_t>(value >> 8), 2)
        .bytes({value})
        .pair(area.width - 1, area.height - 1);
}

DrawScript& DrawScript::clip(std::span<const Rect> areas) {
    constexpr int kNext = 0;
    constexpr int kEnd = 7;
    for (const Rect& area : areas) {
        const int type = &area == &areas.back() ? kEnd : kNext;
        number(static_cast<std::uint32_t>(type << 13 | area.x << 2 | area.y >> 8), 2);
        bytes({area.y}).pair(area.width - 1, area.height - 1);
    }
    return *this;
}

DrawScript& DrawScript::screen(Size size, int colors) {
    deep_ = colors == 256;
    bytes({0x83}).number(0x80000001, 4).number(0x300000, 4).number(0x0101, 4);
    number(colors == 16 ? 1 : 2, 4).number(20, 2).number(1, 2);
    return number(static_cast<std::uint32_t>(size.width), 2)
        .number(static_cast<std::uint32_t>(size.height), 2);
}

DrawScript& DrawScript::fill(const Rect& target, int color) {
    return bytes({3, ica::kCopyPattern.code(), color}).area(target);
}

DrawScript& DrawScript::picture(const ica::Raster& picture, Point at) {
    const Size size = picture.size();
    const int width = size.width - 1;
    const int height = size.height - 1;
    bytes({2}).pair(at.x, at.y);
    number(static_cast<std::uint32_t>(0x20 | (width >> 8) << 11 | (height & 0x700)), 2);
    bytes({width, height});
    const int rows = 2048 / ((size.width + 3) / 4 * 4);
    for (int y = 0; y < size.height; y += rows) {
        const int count = std::min(rows, size.height - y) * size.width;
        number(static_cast<std::uint32_t>(count), 2);
        bytes(std::span(picture.row(y), static_cast<std::size_t>(count)));
    }
    return *this;
}

std::array<std::uint8_t, 8> testLetter(char character) {
    std::array<std::uint8_t, 8> rows{};
    for (std::size_t y = 0; y < rows.size(); ++y) {
        rows[y] = static_cast<std::uint8_t>((character * 37 + static_cast<int>(y) * 91) & 0x7E);
    }
    return rows;
}

DrawScript& DrawScript::text(std::string_view text, Point at, int color, int background) {
    constexpr int kOpaque = 2;
    constexpr int kFollows = 8;  // Only the first letter has a position.
    constexpr int kSmallCache = 3;
    const int width = static_cast<int>(text.size()) * 8;
    bytes({0x82, kOpaque | kFollows});
    textColors(color, background);
    number(static_cast<std::uint32_t>(3 | at.x << 3 | at.y << 14), 3);
    number(static_cast<std::uint32_t>((width - 1) | 7 << 11), 3);
    bool first = true;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto name = static_cast<std::size_t>(text[i]);
        const bool isNew = !sent_[name];
        const int last = i + 1 == text.size() ? 0x10 : 0;
        // A short code cannot be the last one.
        if (!isNew && !last) {
            bytes({static_cast<int>(name) << 1 | 1});
        } else {
            const int code = last | (isNew ? 0x80 : 0x40) | (isNew ? 0x100 : 0) | 0x20;
            number(static_cast<std::uint32_t>(code | static_cast<int>(name) << 9 | kSmallCache << 21), 3);
            bytes({static_cast<int>(name)});
        }
        if (first) number(static_cast<std::uint32_t>(at.x << 1 | at.y << 13), 3);
        first = false;
        if (!isNew) continue;
        sent_[name] = true;
        // The header: 8 x 8 pixels, no offset, and 8 pixels to the next letter.
        number(8 | 8 << 11, 4).number(8 << 13, 3).bytes(testLetter(text[i]));
    }
    return *this;
}

void DrawScript::textColors(int color, int background) {
    if (deep_) {
        bytes({color, background});
    } else {
        bytes({color | background << 4});
    }
}

DrawScript& DrawScript::lines(int flags, int color, std::initializer_list<int> style) {
    constexpr int kCopyPen = 13;
    bytes({0x80, flags});
    if (deep_) {
        bytes({kCopyPen, color});
    } else {
        bytes({kCopyPen | color << 4});
    }
    return bytes(style);
}

DrawScript& DrawScript::point(Point point, bool last) {
    const int value = 2 | (last ? 4 : 0) | point.x << 3 | point.y << 14;
    return number(static_cast<std::uint32_t>(value), 3);
}

DrawScript drawEachCommand(Size size, int colors) {
    const bool deep = colors == 256;
    DrawScript script;
    script.screen(size, colors).bytes({1});

    // Areas with a color, with an operation, with a pattern, and with a clip area.
    script.fill({0, 0, size.width, size.height}, 3).bytes({3, 0x55}).area({5, 5, 20, 20});
    script.bytes({3, 0x5A, 0x90, 0x80 | 0x40 * deep | 0x10 * !deep, 1});
    if (!deep) script.bytes({0x52});
    for (int i = 0; i < (deep ? 64 : 8); ++i) script.bytes({i * 7});
    script.area({30, 0, 30, 30});
    const Rect areas[] = {{50, 30, 10, 2}, {45, 32, 20, 9}, {70, 32, 4, 4}};
    script.bytes({6, 0xF0, 0x8E}).clip(areas);

    // Copy an area, keep an area, and draw it again.
    script.bytes({4}).pair(0, 0x800).area({2, 3, 40, 20});
    script.bytes({4}).pair(0x800, 0).bytes({0x66}).pair(20, 5).clip(areas);
    script.bytes({7, 0, 1, 0, 3, 2, 30, 40});
    if (deep) script.number(0, 2);
    script.bytes({8, 0, 1}).bytes({8, 0x80, 1, 0, 50, 20});

    // Pictures with 1 and 4 bits for each pixel, and with runs of pixels.
    script.bytes({2}).pair(3, 3).number(0, 2).bytes({15, 1}).number(4, 2).bytes({1, 2, 3, 4});
    script.bytes({2}).pair(30, 9).number(0x10 | 0x40, 2).bytes({31, 31}).number(2, 2);
    script.number(0x8000 | 3, 2).bytes({0x82, 0x62, 0x00});  // All of the 512 bytes are 0.
    script.bytes({2}).pair(60, 9).number(0x80 | 0x20 | 2 << 8, 2);
    if (deep) script.bytes({0});
    if (deep) {
        // Packed pixels: two colors, and the format with colors and single bytes.
        script.bytes({2}).pair(40, 40).number(0x20, 2).bytes({7, 3});
        script.number(0x1000 | 6, 2).bytes({200, 9, 0xA5, 0x5A, 0xFF, 0x00});
        script.bytes({2}).pair(50, 40).number(0x21, 2).bytes({3, 0}).bytes({0, 1, 8, 9});
        script.number(4, 2).bytes({0, 1, 0, 1});
        script.picture(ica::Raster({33, 20}), {60, 30});
        // The palette, and two pointers.
        script.bytes({0x87}).number(40, 2).bytes({1, 1, 2, 3, 4, 5, 6});
        script.bytes({0x87}).number(1 << 14 | 50, 2).number(3 << 4, 2).bytes({0, 1, 2, 3});
        script.bytes({0x87}).number(2 << 14 | 60, 2).number(3 << 4, 2);
    }
    script.bytes({5, 0x20 | 0x08 | 1, 4, 7}).bytes(ica::Bytes(256, 0x5A));
    script.bytes({5, 0x80}).bytes({5, 0x10 | 1});
    script.bytes({5, 0x40}).bytes(ica::Bytes(128, 0x0F)).bytes({0}).bytes(ica::Bytes(512, 0x17));

    script.text("Hello", {4, 30}, 1, 7).text("Hello, hello", {4, 40}, 2, 5);
    script.bytes({0x86}).number(3 << 1 | 4 << 3 | 48 << 14, 3).number(95, 3);

    // Lines with gaps, a closed figure, a curve, an ellipse, and the short format.
    constexpr int kStyle = 2;
    script.lines(3 << kStyle, 4, {0}).bytes({0x61}).point({0, 0}).point({90, 55});
    script.lines(7 << kStyle | 1, 5, {1, 2, 2, 0, 1, 0});
    script.number(9 << 3 | 9 << 14, 3).bytes({0xFF}).bytes({0x21}).point({0, 9}).number(1500, 2);
    script.lines(2, 6).bytes({0x61}).point({3, 3}).point({50, 9}).number(1 | 2 << 1 | 9 << 17, 4);
    script.lines(0, 1).bytes({0x18}).point({1, 1}).point({20, 4}).point({9, 30}, true);
    script.bytes({0x04}).point({1, 50}).point({20, 10}).point({60, 70}).point({80, 5}, true);
    script.bytes({0x85}).point({40, 10}).point({90, 50}).point({80, 20}, true);
    return script.bytes({0x81}).number(1 << 1 | 2 << 3 | 1 << 14, 3).number(8 << 3, 2);
}

// --- Compression ---

void Compressor::reset() {
    codes_.clear();
    for (int i = 0; i < 0x100; ++i) codes_[{static_cast<char>(i)}] = i;
    next_ = 0x100;
    limit_ = 2;
    bits_ = 2;
}

Bytes Compressor::compress(std::span<const std::uint8_t> data) {
    Bytes out;
    std::size_t outBits = 0;
    const auto put = [&](int value, int count) {
        for (int bit = count - 1; bit >= 0; --bit, ++outBits) {
            if (outBits % 8 == 0) out.push_back(0);
            if (value >> bit & 1) out.back() |= static_cast<std::uint8_t>(0x80 >> outBits % 8);
        }
    };
    std::string last;  // The string before this one.
    for (std::size_t position = 0; position < data.size();) {
        if (!last.empty() && next_ >= 0x7FF) {
            reset();
            last.clear();
        }
        const int width = last.empty() && limit_ > 2 && next_ - limit_ / 2 == 0xFF ? bits_ - 1 : bits_;
        // Find the longest string.
        std::string best{static_cast<char>(data[position])};
        for (std::string longer = best; position + longer.size() < data.size();) {
            longer.push_back(static_cast<char>(data[position + longer.size()]));
            if (!codes_.contains(longer)) break;
            best = longer;
        }
        int code = codes_[best];
        // The other computer can make one more string from the last one.
        if (!last.empty()) {
            const std::string repeated = last + last.front();
            const auto rest = data.subspan(position);
            if (repeated.size() > best.size() && rest.size() >= repeated.size() &&
                std::equal(repeated.begin(), repeated.end(), rest.begin(), [](char a, std::uint8_t b) {
                    return static_cast<std::uint8_t>(a) == b;
                })) {
                best = repeated;
                code = next_;
            }
        }
        if (code < 0x100) {
            put(code, 9);
        } else {
            const int mask = (1 << (width - 1)) - 1;
            put(1 << (width - 1) | (~(code - 0x100) & mask), width);
        }
        if (!last.empty()) {
            last.push_back(best.front());
            codes_.emplace(last, next_);
            ++next_;
            if (next_ - 0xFF >= limit_) {
                limit_ *= 2;
                ++bits_;
            }
        }
        position += best.size();
        last = best;
    }
    return out;
}

// --- Server ---

IcaServer::IcaServer(Options options) : options_(options) {
    data_.assign(ica::kGreeting.begin(), ica::kGreeting.end());
    /** Add a record of the handshake. */
    const auto add = [&](std::uint8_t type, std::initializer_list<std::uint8_t> record) {
        data_.push_back(type);
        putNumber(data_, static_cast<std::uint32_t>(record.size()), 2);
        data_.insert(data_.end(), record.begin(), record.end());
    };
    add(0, {2});
    add(2, {12, 0, 4, 2, 1, 4, 4, 0, 0, 8, 6, 0});
    if (options.encrypt) add(2, {12, 0, 3, 4, 1, 1, 1, 0, 0x0B, 0, 0, 0});
    if (options.compress) add(2, {12, 0, 2, 4, 1, 1, 1, 0, 0x0C, 0, 0, 0});
    add(2, {8, 0, 0, 5, 1, 1, 1, 0});
    hasHeader_ = options.encrypt;
    if (options.encrypt) {
        sendBuffer({2, 0});
        encrypts_ = true;
        chain_ = options.key | 0x43;
    }
    if (options.compress) {
        Bytes start{4};
        encrypt(start);
        if (hasHeader_) start.insert(start.begin(), 1);
        sendBuffer(start);
    }
}

void IcaServer::sendBuffer(const Bytes& buffer) {
    const auto header = ica::encodeHeader({static_cast<std::uint16_t>(buffer.size()), options_.priority});
    data_.insert(data_.end(), header.begin(), header.end());
    data_.insert(data_.end(), buffer.begin(), buffer.end());
}

void IcaServer::encrypt(Bytes& buffer) {
    if (!encrypts_) return;
    for (std::uint8_t& byte : buffer) {
        byte = static_cast<std::uint8_t>(byte ^ options_.key ^ chain_);
        chain_ = byte;
    }
}

IcaServer& IcaServer::send(std::span<const std::uint8_t> commands) {
    constexpr std::size_t kBuffer = 500;
    while (!commands.empty()) {
        const auto part = commands.first(std::min(commands.size(), kBuffer));
        commands = commands.subspan(part.size());
        Bytes buffer(part.begin(), part.end());
        if (options_.compress) {
            buffer = compressor_.compress(part);
            buffer.insert(buffer.begin(), 1);
        }
        encrypt(buffer);
        if (hasHeader_) buffer.insert(buffer.begin(), encrypts_ ? 1 : 0);
        sendBuffer(buffer);
    }
    return *this;
}

IcaServer& IcaServer::draw(const DrawScript& drawing) {
    constexpr int kLongChannelData = 0x31;
    constexpr int kPictureChannel = 9;
    constexpr std::size_t kLongest = 8000;
    std::span<const std::uint8_t> rest = drawing.data();
    Bytes commands;
    while (!rest.empty()) {
        const auto part = rest.first(std::min(rest.size(), kLongest));
        rest = rest.subspan(part.size());
        commands.push_back(kLongChannelData);
        putNumber(commands, static_cast<std::uint32_t>(part.size() + 1), 2);
        commands.push_back(kPictureChannel);
        commands.insert(commands.end(), part.begin(), part.end());
    }
    return send(commands);
}

IcaServer& IcaServer::stopEncryption() {
    constexpr std::string_view kName = "OffCrypt ";
    Bytes message(64 - kName.size());
    message.insert(message.end(), kName.begin(), kName.end());
    encrypt(message);
    message.insert(message.begin(), 6);
    sendBuffer(message);
    encrypts_ = false;
    hasHeader_ = false;
    return *this;
}

}  // namespace solidvnc::test
