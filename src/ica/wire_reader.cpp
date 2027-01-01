// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// docs/thinwire.md describes the formats.
#include "wire_reader.h"

#include "solidvnc/base/error.h"

namespace solidvnc::ica {
namespace {

/** A limit for the rectangles of one command, because a server can be hostile. */
constexpr std::size_t kMaxRectangles = 64 * 1024;

/** The type number that ends a list of rectangles. */
constexpr int kEndOfList = 7;

/** A rectangle as its four edges. The deltas of the format operate on the edges. */
struct Edges {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;

    /** Get the rectangle. */
    Rect rect() const { return {left, top, right - left, bottom - top}; }
};

/**
 * Get a rectangle that is directly below a different one.
 * @param above   The rectangle above.
 * @param height  The height of the new rectangle.
 * @param left    The change of the left edge.
 * @param right   The change of the right edge.
 */
Edges below(const Edges& above, int height, int left, int right) {
    return {above.left + left, above.bottom, above.right + right, above.bottom + height};
}

}  // namespace

Size SizeReader::read(WireReader& reader, int format) {
    switch (format) {
        case 0:
            break;
        case 1:
            last_ = {1, reader.u8() + 1};
            break;
        case 2:
            last_ = {reader.u8() + 1, 1};
            break;
        case 3: {
            const int value = reader.u8();
            last_ = {(value >> 6) + 1, (value & 0x3F) + 1};
            break;
        }
        case 4: {
            const int value = reader.u8();
            last_ = {(value & 0x3F) + 1, (value >> 6) + 1};
            break;
        }
        case 5: {
            const int value = reader.u16();
            last_ = {(value & 0xFF) + 1, (value >> 8) + 1};
            break;
        }
        case 6: {
            const int value = reader.u16();
            last_ = {(value & 0x1FF) + 1, (value >> 9) + 1};
            break;
        }
        default: {
            const Pair value = reader.pair();
            last_ = {value.first + 1, value.second + 1};
            break;
        }
    }
    return last_;
}

ShortPosition readShortPosition(WireReader& reader) {
    const std::uint32_t low = reader.u16();
    const std::uint32_t value = low << 8 | reader.u8();
    return {{static_cast<int>(value >> 10 & 0x7FF), static_cast<int>(value & 0x3FF)},
            static_cast<int>(value >> 21)};
}

std::vector<Rect> readClipArea(WireReader& reader) {
    std::vector<Rect> area;
    Edges row;   // The first rectangle of the last row.
    Edges last;  // The last rectangle.
    for (int type = 0; type != kEndOfList;) {
        if (area.size() == kMaxRectangles) throw LimitError("The clip area of the server is too large.");
        const std::uint32_t value = type == 1 ? std::uint32_t{reader.u8()} << 8 : reader.u16();
        const int next = static_cast<int>(value >> 13);
        switch (type) {
            case 0: {
                const int x = static_cast<int>(value >> 2 & 0x7FF);
                const int y = static_cast<int>((value & 3) << 8 | reader.u8());
                const Pair size = reader.pair();
                row = {x, y, x + size.first + 1, y + size.second + 1};
                last = row;
                break;
            }
            case 1:
                last = row = below(row, 1, signedBits(value, 10, 3), signedBits(value, 8, 2));
                break;
            case 2:
                last = row = below(row, static_cast<int>(value >> 10 & 7) + 1,
                                   signedBits(value, 5, 5), signedBits(value, 0, 5));
                break;
            case 3:
                last = row = below(row, static_cast<int>(value >> 6 & 0x7F) + 1,
                                   signedBits(value, 3, 3), signedBits(value, 0, 3));
                break;
            case 4: {
                const std::uint32_t edges = value << 8 | reader.u8();
                last = row = below(row, static_cast<int>(value >> 4 & 0x1FF) + 1,
                                   signedBits(edges, 6, 6), signedBits(edges, 0, 6));
                break;
            }
            case 5:
                last.left = last.right + static_cast<int>(value >> 7 & 0x3F) + 1;
                last.right = last.left + static_cast<int>(value & 0x7F) + 1;
                break;
            default: {
                last.left = last.right + static_cast<int>(value >> 3 & 0x3FF) + 1;
                last.right = last.left + static_cast<int>((value & 7) << 8 | reader.u8()) + 1;
                break;
            }
        }
        area.push_back(last.rect());
        type = next;
    }
    return area;
}

}  // namespace solidvnc::ica
