// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "rdp_server.h"

#include <algorithm>
#include <array>

#include "der.h"

namespace solidvnc::test {
namespace {

using rdp::ByteView;
using rdp::Bytes;
using rdp::PduWriter;

constexpr std::uint16_t kUser = 1007;
constexpr std::uint32_t kShare = 0x103EA;

/**
 * Change a pixel to a color number.
 * @param pixel      The pixel.
 * @param colorBits  The number of bits.
 */
std::uint32_t toNumber(Pixel pixel, int colorBits) {
    const std::uint32_t red = pixel >> 16 & 255, green = pixel >> 8 & 255, blue = pixel & 255;
    switch (colorBits) {
        case 8: return (red >> 5) << 5 | (green >> 5) << 2 | blue >> 6;
        case 15: return (red >> 3) << 10 | (green >> 3) << 5 | blue >> 3;
        case 16: return (red >> 3) << 11 | (green >> 2) << 5 | blue >> 3;
        default: return pixel;
    }
}

/**
 * Add a color number.
 * @param out        The destination.
 * @param value      The number.
 * @param colorBits  The number of bits.
 */
void addColor(PduWriter& out, std::uint32_t value, int colorBits) {
    for (int i = 0; i < rdp::bytesPerPixel(colorBits); ++i) {
        out.u8(static_cast<std::uint8_t>(value >> (8 * i)));
    }
}

/** Compresses color numbers with run lengths. It uses each type of command. */
class RunLengthEncoder {
public:
    /**
     * Prepare the encoder.
     * @param values     The color numbers, with the bottom row first.
     * @param width      The width of a row.
     * @param colorBits  The number of bits.
     */
    RunLengthEncoder(const std::vector<std::uint32_t>& values, std::size_t width, int colorBits)
        : values_(values), width_(width), bits_(colorBits), foreground_((1U << colorBits) - 1) {}

    /** Get the compressed data. */
    PduWriter encode() {
        bool afterBackground = false;
        std::size_t copied = 0;  // The pixels before the position that no command has yet.
        while (position_ < values_.size()) {
            if (position_ == width_) afterBackground = false;
            // A command for the row before must not continue from the first row.
            const std::size_t limit =
                position_ < width_ ? width_ - position_ : values_.size() - position_;
            const std::size_t background = count(limit, [&](std::size_t i) { return values_[i] == above(i); });
            const std::size_t same =
                count(limit, [&](std::size_t i) { return values_[i] == values_[position_]; });
            const std::uint32_t change = values_[position_] ^ above(position_);
            const std::size_t mixed = count(limit, [&](std::size_t i) { return values_[i] == (above(i) ^ change); });
            const std::size_t masked = count(limit, [&](std::size_t i) {
                return values_[i] == above(i) || values_[i] == (above(i) ^ change);
            });
            const std::size_t pairs = countPairs(limit);
            std::size_t used = 0;
            // A second background command would change its first pixel.
            if (background >= 4 && !(afterBackground && copied == 0)) {
                copyUntil(copied);
                command(0x00, 0xF0, background, 31);
                used = background;
                afterBackground = true;
            } else if (same >= 4) {
                copyUntil(copied);
                command(0x60, 0xF3, same, 31);
                addColor(out_, values_[position_], bits_);
                used = same;
            } else if (mixed >= 4) {
                copyUntil(copied);
                setForeground(change, 0x20, 0xF1, 31, 0xC0, 0xF6, mixed);
                used = mixed;
            } else if (pairs >= 4) {
                copyUntil(copied);
                command(0xE0, 0xF8, pairs, 15);
                addColor(out_, values_[position_], bits_);
                addColor(out_, values_[position_ + 1], bits_);
                used = pairs * 2;
            } else if (masked >= 16) {
                copyUntil(copied);
                used = masked / 8 * 8;
                mask(change, used);
            }
            if (used == 0) {
                ++copied;
                ++position_;
                continue;
            }
            if (!(background >= 4 && used == background && afterBackground)) afterBackground = false;
            copied = 0;
            position_ += used;
        }
        copyUntil(copied);
        return out_;
    }

private:
    /** Get the pixel in the row before. */
    std::uint32_t above(std::size_t i) const { return i < width_ ? 0 : values_[i - width_]; }

    /**
     * Count the next pixels that have a property.
     * @param limit     The maximum number.
     * @param property  The property.
     */
    template <class Property>
    std::size_t count(std::size_t limit, Property property) const {
        std::size_t n = 0;
        while (n < std::min<std::size_t>(limit, 0xFFF8) && property(position_ + n)) ++n;
        return n;
    }

    /**
     * Count the next pairs that are the same.
     * @param limit  The maximum number of pixels.
     */
    std::size_t countPairs(std::size_t limit) const {
        const std::size_t n = count(limit, [&](std::size_t i) {
            return values_[i] == values_[position_ + (i - position_) % 2];
        });
        return n / 2;
    }

    /**
     * Write the type and the length of a command.
     * @param shortCode  The code of the form with the length in the same byte.
     * @param longCode   The code of the form with a length of 16 bits.
     * @param length     The length.
     * @param largest    The largest length in the same byte.
     */
    void command(int shortCode, int longCode, std::size_t length, std::size_t largest) {
        if (length <= largest) {
            out_.u8(static_cast<std::uint8_t>(shortCode | static_cast<int>(length)));
        } else if (length <= largest + 256) {
            out_.u8(static_cast<std::uint8_t>(shortCode));
            out_.u8(static_cast<std::uint8_t>(length - largest - 1));
        } else {
            out_.u8(static_cast<std::uint8_t>(longCode));
            out_.le16(static_cast<std::uint32_t>(length));
        }
    }

    /** Write a command that can also set the foreground color. */
    void setForeground(std::uint32_t color, int shortCode, int longCode, std::size_t largest,
                       int shortSet, int longSet, std::size_t length) {
        if (color == foreground_) return command(shortCode, longCode, length, largest);
        command(shortSet, longSet, length, 15);
        addColor(out_, color, bits_);
        foreground_ = color;
    }

    /**
     * Write masks.
     * @param color   The foreground color.
     * @param length  The number of pixels. 8 divides it.
     */
    void mask(std::uint32_t color, std::size_t length) {
        const bool change = color != foreground_;
        const std::size_t largest = change ? 15 : 31;
        if (length / 8 <= largest) {
            out_.u8(static_cast<std::uint8_t>((change ? 0xD0 : 0x40) | static_cast<int>(length / 8)));
        } else {
            out_.u8(change ? 0xF7 : 0xF2);
            out_.le16(static_cast<std::uint32_t>(length));
        }
        if (change) addColor(out_, color, bits_);
        foreground_ = color;
        for (std::size_t i = 0; i < length; i += 8) {
            int bits = 0;
            for (std::size_t bit = 0; bit < 8; ++bit) {
                const std::size_t at = position_ + i + bit;
                if (values_[at] != above(at)) bits |= 1 << bit;
            }
            out_.u8(static_cast<std::uint8_t>(bits));
        }
    }

    /**
     * Write the pixels before the position as color numbers.
     * @param length  The number of pixels.
     */
    void copyUntil(std::size_t length) {
        const std::size_t start = position_ - length;
        for (std::size_t done = 0; done < length;) {
            const std::size_t part = std::min<std::size_t>(length - done, 0xFFFF);
            const std::uint32_t white = bits_ == 15 ? 0x7FFF : (1U << bits_) - 1;
            const std::uint32_t first = values_[start + done];
            if (part == 1 && (first == white || first == 0)) {
                out_.u8(first == white ? 0xFD : 0xFE);
            } else {
                command(0x80, 0xF4, part, 31);
                for (std::size_t i = 0; i < part; ++i) addColor(out_, values_[start + done + i], bits_);
            }
            done += part;
        }
    }

    const std::vector<std::uint32_t>& values_;
    std::size_t width_;
    int bits_;
    std::uint32_t foreground_;
    std::size_t position_ = 0;
    PduWriter out_;
};

/**
 * Compress with the planar method.
 * @param values  The pixels, with the bottom row first.
 * @param width   The width of a row.
 */
PduWriter encodePlanar(const std::vector<std::uint32_t>& values, std::size_t width) {
    PduWriter out;
    out.u8(0x30);  // Run lengths, and no alpha values.
    for (const int shift : {16, 8, 0}) {
        for (std::size_t start = 0; start < values.size(); start += width) {
            std::vector<std::uint8_t> row(width);
            for (std::size_t x = 0; x < width; ++x) {
                const auto value = static_cast<std::uint8_t>(values[start + x] >> shift);
                row[x] = value;
                if (start == 0) continue;
                // The lowest bit of a difference is its sign.
                const int change = static_cast<std::int8_t>(
                    value - static_cast<std::uint8_t>(values[start + x - width] >> shift));
                row[x] = static_cast<std::uint8_t>(change < 0 ? -change * 2 - 1 : change * 2);
            }
            std::uint8_t last = 0;
            for (std::size_t x = 0; x < width;) {
                std::size_t run = 0;
                while (run < 47 && x + run < width && row[x + run] == last) ++run;
                if (run >= 16) {
                    out.u8(static_cast<std::uint8_t>((run % 16) << 4 | run / 16));
                    x += run;
                    continue;
                }
                if (run >= 3) {
                    out.u8(static_cast<std::uint8_t>(run));
                    x += run;
                    continue;
                }
                // Some values, and the run after them.
                const std::size_t begin = x;
                run = 0;
                while (x < width && x - begin < 15 && run < 3) {
                    run = x > begin && row[x] == row[x - 1] ? run + 1 : 0;
                    ++x;
                }
                if (run < 3) run = 0;
                const std::size_t count = x - begin - run;
                out.u8(static_cast<std::uint8_t>(count << 4 | run));
                for (std::size_t i = 0; i < count; ++i) out.u8(row[begin + i]);
                last = row[begin + count - 1];
            }
        }
    }
    return out;
}

/** Get the bytes of a message. */
Bytes toBytes(const PduWriter& writer) { return {writer.data().begin(), writer.data().end()}; }

}  // namespace

const rdp::Palette& testPalette() {
    static const rdp::Palette palette = [] {
        rdp::Palette colors{};
        for (std::uint32_t i = 0; i < colors.size(); ++i) {
            colors[i] = (i >> 5) * 255 / 7 << 16 | (i >> 2 & 7) * 255 / 7 << 8 | (i & 3) * 85;
        }
        return colors;
    }();
    return palette;
}

Framebuffer reduceColors(const Framebuffer& picture, int colorBits) {
    Framebuffer result = picture;
    const Size size = picture.size();
    std::transform(picture.row(0), picture.row(size.height), result.row(0), [&](Pixel pixel) {
        return rdp::toPixel(toNumber(pixel, colorBits), colorBits, testPalette());
    });
    return result;
}

Bytes encodeBitmap(const Framebuffer& picture, const Rect& area, int colorBits, bool compress) {
    std::vector<std::uint32_t> values;
    for (int y = area.height - 1; y >= 0; --y) {
        const Pixel* const row = picture.row(area.y + y) + area.x;
        for (int x = 0; x < area.width; ++x) values.push_back(toNumber(row[x], colorBits));
    }
    const auto width = static_cast<std::size_t>(area.width);
    if (compress) {
        return toBytes(colorBits == 32 ? encodePlanar(values, width)
                                       : RunLengthEncoder(values, width, colorBits).encode());
    }
    PduWriter out;
    for (std::size_t i = 0; i < values.size(); ++i) {
        addColor(out, values[i], colorBits);
        while ((i + 1) % width == 0 && out.size() % 4 != 0) out.u8(0);
    }
    return toBytes(out);
}

std::vector<Bytes> virtualMessages(ByteView client, std::uint16_t channel) {
    /** Stop the test for a part that is not correct. */
    const auto require = [](bool correct) {
        if (!correct) throw std::logic_error("A part of a virtual channel is not correct.");
    };
    std::vector<Bytes> messages;
    Bytes joined;
    rdp::PduReader in(client);
    while (in.left() > 0) {
        if (in.u8() != 3) {  // An input packet has 2 bytes for its length.
            in.skip((in.big16() & 0x7FFF) - 3U);
            continue;
        }
        in.skip(1);
        rdp::PduReader packet = in.part(in.big16() - 4U);
        packet.skip(3);
        if (packet.u8() != 0x64) continue;
        packet.skip(2);
        if (packet.big16() != channel) continue;
        packet.skip(3);
        const std::uint32_t total = packet.u32();
        const std::uint32_t flags = packet.u32();
        require(packet.left() <= 1600 && ((flags & 1) != 0) == joined.empty());
        joined.insert(joined.end(), packet.rest().begin(), packet.rest().end());
        require(((flags & 2) != 0) == (joined.size() == total));
        if (flags & 2) messages.push_back(std::exchange(joined, {}));
    }
    return messages;
}

RdpServer::RdpServer(Size size, int colorBits, bool sound) : colorBits_(colorBits) {
    std::vector<std::uint16_t> channels{kRdpClipboard, kRdpDynamic};
    if (sound) channels.insert(channels.end(), {kRdpSound, kRdpSound + 1});
    PduWriter blocks;
    blocks.le16(0x0C01).le16(12).le32(0x00080004).le32(1);
    blocks.le16(0x0C03).le16(static_cast<std::uint32_t>(8 + (channels.size() + 1) / 2 * 4));
    blocks.le16(kRdpChannel).le16(static_cast<std::uint32_t>(channels.size()));
    for (const std::uint16_t channel : channels) blocks.le16(channel);
    blocks.zeros(channels.size() % 2 * 2);
    blocks.le16(0x0C02).le16(12).le32(0).le32(0);
    PduWriter conference;
    conference.add({0, 5, 0, 0x14, 0x7C, 0, 1}).u8(0x2A);
    conference.add({0x14, 0x76, 0x0A, 1, 1, 0, 1, 0xC0, 0}).text("McDn");
    conference.u16(static_cast<std::uint16_t>(0x8000 | blocks.size())).bytes(blocks.data());
    const Bytes success{0};
    using rdp::DerTag;
    add(rdp::derItem(DerTag::ConnectResponse,
                     {rdp::derItem(DerTag::Enumerated, {success}), rdp::derInteger(0),
                      rdp::derItem(DerTag::Sequence, {rdp::derInteger(34)}),
                      rdp::derItem(DerTag::OctetString, {conference.data()})}));
    add(Bytes{0x2E, 0, 0, kUser - 1001});
    channels.insert(channels.begin(), {kUser, kRdpChannel});
    for (const std::uint16_t channel : channels) {
        PduWriter join;
        join.add({0x3E, 0, 0, kUser - 1001}).u16(channel).u16(channel);
        add(join.data());
    }
    // The client needs no license.
    send(PduWriter().le32(0x80).add({0xFF, 3}).le16(16).le32(7).le32(2).le32(0));
    activate(size);
    if (colorBits == 8) {
        PduWriter colors;
        colors.le16(2).le16(0).le32(256);
        for (const Pixel color : testPalette()) {
            colors.add({static_cast<std::uint8_t>(color >> 16), static_cast<std::uint8_t>(color >> 8),
                        static_cast<std::uint8_t>(color)});
        }
        sendFast(2, colors.data());
    }
}

RdpServer& RdpServer::activate(Size size) {
    PduWriter bitmap;
    bitmap.le16(2).le16(28).le16(static_cast<std::uint32_t>(colorBits_)).le16(1).le16(1).le16(1);
    bitmap.le16(static_cast<std::uint32_t>(size.width)).le16(static_cast<std::uint32_t>(size.height));
    bitmap.zeros(12);
    PduWriter input;
    input.le16(13).le16(88).le16(0x3D).zeros(82);
    PduWriter active;
    active.le32(kShare).le16(4);
    active.le16(static_cast<std::uint32_t>(bitmap.size() + input.size() + 4)).text("RDP").u8(0);
    active.le16(2).le16(0).bytes(bitmap.data()).bytes(input.data()).pad(4);
    PduWriter share;
    share.le16(static_cast<std::uint32_t>(active.size() + 6)).le16(0x11).le16(kRdpChannel);
    send(share.add(active.data()));
    return sendData(rdp::ShareDataType::FontMap, PduWriter().zeros(4).le16(3).le16(4));
}

void RdpServer::add(ByteView message) {
    PduWriter packet;
    packet.add({3, 0}).u16(static_cast<std::uint16_t>(message.size() + 7));
    packet.add({2, 0xF0, 0x80}).bytes(message);
    data_.insert(data_.end(), packet.data().begin(), packet.data().end());
}

void RdpServer::addData(std::uint16_t channel, ByteView data) {
    PduWriter out;
    out.add({0x68, 0, 1}).u16(channel).u8(0x70);
    out.u16(static_cast<std::uint16_t>(0x8000 | data.size())).bytes(data);
    add(out.data());
}

RdpServer& RdpServer::send(const PduWriter& message) {
    addData(kRdpChannel, message.data());
    return *this;
}

RdpServer& RdpServer::sendVirtual(std::uint16_t channel, ByteView message, std::size_t part) {
    const std::size_t total = message.size();
    for (std::size_t start = 0; start < total; start += part) {
        const ByteView data = message.subspan(start, std::min(part, total - start));
        PduWriter out;
        out.le32(static_cast<std::uint32_t>(total));
        out.le32((start == 0 ? 1U : 0U) | (start + part >= total ? 2U : 0U)).add(data);
        addData(channel, out.data());
    }
    return *this;
}

RdpServer& RdpServer::sendClipboard(std::uint16_t type, std::uint16_t flags, ByteView contents) {
    PduWriter out;
    out.le16(type).le16(flags).le32(static_cast<std::uint32_t>(contents.size())).add(contents);
    return sendVirtual(kRdpClipboard, out.data());
}

RdpServer& RdpServer::sendData(rdp::ShareDataType type, const PduWriter& contents) {
    PduWriter share;
    share.le16(static_cast<std::uint32_t>(contents.size() + 18)).le16(0x17).le16(kRdpChannel);
    share.le32(kShare).add({0, 1}).le16(static_cast<std::uint32_t>(contents.size() + 4));
    share.u8(static_cast<std::uint8_t>(type)).pad(3);
    return send(share.add(contents.data()));
}

RdpServer& RdpServer::sendFast(int type, ByteView contents, std::size_t part) {
    const std::size_t total = contents.size();
    for (std::size_t start = 0; start == 0 || start < total; start += part) {
        const ByteView data = contents.subspan(start, std::min(part, total - start));
        const bool first = start == 0;
        const bool last = start + part >= total;
        const int position = first ? (last ? 0 : 2) : last ? 1 : 3;
        PduWriter packet;
        packet.u8(0).u16(static_cast<std::uint16_t>(0x8000 | (data.size() + 6)));
        packet.u8(static_cast<std::uint8_t>(type | position << 4));
        packet.le16(static_cast<std::uint32_t>(data.size())).add(data);
        data_.insert(data_.end(), packet.data().begin(), packet.data().end());
    }
    return *this;
}

RdpServer& RdpServer::draw(const Framebuffer& picture, bool compress) {
    constexpr int kTile = 64;
    const Size size = picture.size();
    for (int top = 0; top < size.height; top += kTile) {
        for (int left = 0; left < size.width; left += kTile) {
            const Rect area = Rect{left, top, kTile, kTile}.intersect({0, 0, size.width, size.height});
            const Bytes bitmap = encodeBitmap(picture, area, colorBits_, compress);
            PduWriter update;
            update.le16(1).le16(1);
            for (const int value : {left, top, left + area.width - 1, top + area.height - 1,
                                    area.width, area.height, colorBits_, compress ? 0x401 : 0,
                                    static_cast<int>(bitmap.size())}) {
                update.le16(static_cast<std::uint32_t>(value));
            }
            sendFast(1, update.add(bitmap).data());
        }
    }
    return *this;
}

rdp::Bytes securityAnswer(std::uint8_t type, std::uint8_t value) {
    return {3, 0, 0, 19, 14, 0xD0, 0, 0, 0, 0, 0, type, 0, 8, 0, value, 0, 0, 0};
}

ClientStart serveSecurely(Stream& stream, const tls::Credentials& credentials,
                          const Bytes& answer, const Bytes& data, std::size_t wanted) {
    ClientStart result;
    /** Read until there are sufficient bytes, or until the end. */
    const auto read = [](Stream& source, Bytes& out, std::size_t count) {
        std::array<std::uint8_t, 4096> buffer;
        while (out.size() < count) {
            const std::size_t more =
                source.readSome(std::span(buffer).first(std::min(buffer.size(), count - out.size())));
            if (more == 0) return;
            out.insert(out.end(), buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(more));
        }
    };
    try {
        read(stream, result.request, 4);
        if (result.request.size() < 4) return result;
        read(stream, result.request, static_cast<std::size_t>(result.request[2] << 8 | result.request[3]));
        stream.write(answer);
        const auto secure = tls::TlsStream::accept(stream, credentials);
        secure->write(data);
        read(*secure, result.data, wanted);
    } catch (const Error&) {
        // The client refused the server.
    }
    return result;
}

}  // namespace solidvnc::test
