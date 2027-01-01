// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The commands that draw text. docs/thinwire.md describes them.
#include <algorithm>
#include <span>

#include "solidvnc/base/error.h"
#include "palette_thinwire.h"

namespace solidvnc::ica {
namespace {

/** The flags of a text command. */
enum TextFlag : int {
    kSameColors = 0x01,
    kOpaque = 0x02,         ///< Fill the area with the background color first.
    kFixedPitch = 0x04,     ///< All of the letters have the same distance.
    kSamePitch = 0x08,      ///< With kFixedPitch: use the last distance again.
    kWidthIsAdvance = 0x10, ///< The distance to the next letter comes from the width.
    kSameArea = 0x20,       ///< Use the last area with a different right edge.
};

/** The picture of a letter, and its position in the text. */
struct Glyph {
    static constexpr std::size_t kHeaderSize = 7;

    std::uint64_t header = 0;  ///< The properties as the server sends them.
    std::vector<std::uint8_t> rows;

    /** Get the size. */
    Size size() const {
        return {static_cast<int>(header & 0x7FF), static_cast<int>(header >> 11 & 0x3FF)};
    }

    /** Get the distance from the text position to the top left corner. */
    Point offset() const {
        return {signedBits(static_cast<std::uint32_t>(header >> 32), 1, 12),
                signedBits(static_cast<std::uint32_t>(header), 21, 11)};
    }

    /** Get the distance to the next letter. */
    int advance() const { return static_cast<int>(header >> kAdvanceShift & 0x7FF); }

    /**
     * Change the distance to the next letter.
     * @param distance  The distance.
     */
    void setAdvance(int distance) {
        header &= (std::uint64_t{1} << kAdvanceShift) - 1;
        header |= static_cast<std::uint64_t>(distance & 0x7FF) << kAdvanceShift;
    }

    /** Get the distance to the next letter if it is the width. One bit can make it larger. */
    int widthAdvance() const { return size().width + static_cast<int>(header >> 32 & 1); }

    /** Get the number of bytes in each row. */
    int rowBytes() const { return std::max((size().width + 7) / 8, 1); }

private:
    static constexpr int kAdvanceShift = 45;
};

/** The instructions for one letter. */
struct GlyphCode {
    int handle = 0;
    int cacheType = 0;
    bool last = false;
    bool cached = true;
    bool store = false;
    bool hasAdvance = false;
};

/** Draws lines of text. */
class TextCommands final : public CommandGroup {
public:
    bool run(int number, Workspace& work) override {
        constexpr int kInArea = 0x82;
        constexpr int kInRectangle = 0x84;
        constexpr int kInRectangles = 0x85;
        constexpr int kLines = 0x86;
        switch (number) {
            case kInArea:
            case kInRectangle:
            case kInRectangles:
                drawText(work, number == kInRectangles);
                return true;
            case kLines:
                drawLines(work);
                return true;
            default:
                return false;
        }
    }

private:
    /**
     * Do a command that draws letters.
     * @param work       The shared data.
     * @param hasClip    True if a list of clip rectangles follows the area.
     */
    void drawText(Workspace& work, bool hasClip) {
        WireReader& reader = work.reader;
        const int flags = reader.u8();
        if (!(flags & kSameColors)) readColors(work);
        if (flags & kFixedPitch && !(flags & kSamePitch)) {
            pitch_ = static_cast<std::int16_t>(reader.u16());
        }
        if (flags & kSameArea) {
            area_.width += static_cast<std::int8_t>(reader.u8());
        } else {
            const std::uint32_t position = reader.u24();
            constexpr int kBytes[] = {0, 1, 2, 3, 2, 2, 2, 2};
            const auto type = position & 7;
            readAreaSize(type, reader.number(kBytes[type]));
            setArea(position);
        }
        complexClip_ = hasClip;
        clip_.clear();
        if (hasClip) readClip(reader);
        if (clip_.empty()) {
            complexClip_ = false;
            clip_.push_back(area_);
        }
        if (flags & kOpaque) fill(work, area_, background_);
        drawGlyphs(work, flags);
    }

    /**
     * Do the command that draws the lines below or through a text.
     * @param work  The shared data.
     */
    void drawLines(Workspace& work) {
        std::uint32_t position = 0;
        do {
            position = work.reader.u24();
            const std::uint32_t type = position >> 1 & 3;
            readAreaSize(type, work.reader.number(static_cast<int>(type)));
            setArea(position);
            if (complexClip_) {
                fill(work, area_, text_);
            } else {
                const Brush brush = Brush::solid(text_);
                work.canvas.draw(area_, kCopyPattern, &brush);
            }
        } while (position & 1);
    }

    /**
     * Read the two colors of the text.
     * @param work  The shared data.
     */
    void readColors(Workspace& work) {
        text_ = work.reader.u8();
        if (work.deep()) {
            background_ = work.reader.u8();
        } else {
            background_ = text_ >> 4;
            text_ &= 0xF;
        }
    }

    /**
     * Get the size of the text area.
     * @param type   The format. Some formats change only the width.
     * @param value  The data.
     */
    void readAreaSize(std::uint32_t type, std::uint32_t value) {
        constexpr int kWidthOnly = 32;
        // The number of bits of the width. The other bits are the height.
        constexpr int kWidthBits[] = {0, kWidthOnly, 11, 11, kWidthOnly, 10, 9, 8};
        const int bits = kWidthBits[type];
        if (bits == 0) return;
        if (bits == kWidthOnly) {
            size_.width = static_cast<int>(value);
            return;
        }
        size_.width = static_cast<int>(value & ((1U << bits) - 1));
        size_.height = static_cast<int>(value >> bits & 0x3FF);
    }

    /**
     * Set the area of the text.
     * @param position  The data of the position.
     */
    void setArea(std::uint32_t position) {
        area_ = {static_cast<int>(position >> 3 & 0x7FF), static_cast<int>(position >> 14 & 0x3FF),
                 size_.width + 1, size_.height + 1};
    }

    /**
     * Read the clip rectangles. Each one has the distances from the one before it.
     * @param reader  The source.
     */
    void readClip(WireReader& reader) {
        int left = 0;
        int top = 0;
        int right = 0;
        int bottom = 0;
        for (int count = reader.u8(); count > 0; --count) {
            std::uint32_t value = reader.u16();
            switch (value & 3) {
                case 0:
                    left += signedBits(value, 2, 4);
                    top += signedBits(value, 6, 3);
                    right += signedBits(value, 9, 4);
                    bottom += signedBits(value, 13, 3);
                    break;
                case 1:
                    value |= std::uint32_t{reader.u8()} << 16;
                    left += signedBits(value, 2, 6);
                    top += signedBits(value, 8, 5);
                    right += signedBits(value, 13, 6);
                    bottom += signedBits(value, 19, 5);
                    break;
                case 2:  // To the right of the last one.
                    value |= std::uint32_t{reader.u8()} << 16;
                    left = right + static_cast<int>(value >> 2 & 0x7FF);
                    right = left + static_cast<int>(value >> 13 & 0x7FF);
                    break;
                default: {
                    const std::uint32_t high = reader.u32();
                    left += signedBits(value, 2, 12);
                    top += signedBits(value >> 14 | high << 2, 0, 11);
                    right += signedBits(high, 9, 12);
                    bottom += signedBits(high, 21, 11);
                    break;
                }
            }
            clip_.push_back({left, top, right - left, bottom - top});
        }
    }

    /**
     * Fill an area in the clip rectangles.
     * @param work   The shared data.
     * @param area   The area.
     * @param color  The color number.
     */
    void fill(Workspace& work, const Rect& area, std::uint8_t color) const {
        const Brush brush = Brush::solid(color);
        for (const Rect& clip : clip_) {
            work.canvas.draw(area.intersect(clip), kCopyPattern, &brush);
        }
    }

    /**
     * Read the letters and draw them.
     * @param work   The shared data.
     * @param flags  The flags of the command.
     */
    void drawGlyphs(Workspace& work, int flags) {
        const bool fixed = (flags & kFixedPitch) != 0;
        // With these flags, only the first letter has a position.
        const bool flows = (flags & (kFixedPitch | kSamePitch)) != 0;
        int positionMode = flags >> 6;
        bool first = true;
        Point pen;       // The position of the next letter.
        int start = 0;   // The text position of the last letter, without its offset.
        int step = 0;    // The distance from the last letter to the next one.
        for (GlyphCode code; !code.last;) {
            if (!readCode(work.reader, code, pen)) continue;
            const bool continues = flows && !first;
            if (!continues) {
                readPosition(work.reader, positionMode, first);
                positionMode = 0;
                first = false;
            }
            readGlyph(work, code, (flags & kWidthIsAdvance) != 0);
            if (!continues) {
                start = pen.x = position_.x;
            } else if (fixed) {
                pen.x += pitch_;
            } else {
                start += step;
            }
            if (!fixed) {
                step = glyph_.advance();
                pen.x = start + glyph_.offset().x;
            }
            if (!continues) line_ = position_.y;
            pen.y = line_ + glyph_.offset().y;
            const Size size = glyph_.size();
            const Rect target{pen.x, pen.y, size.width, size.height};
            for (const Rect& clip : clip_) {
                work.canvas.stencil(target, clip.intersect(area_), glyph_.rows, text_);
            }
        }
    }

    /**
     * Read the code of the next letter.
     * @param reader  The source.
     * @param code    Receives the code.
     * @param pen     The position of the letter. Spaces change it.
     * @return False if there is no letter to draw.
     */
    bool readCode(WireReader& reader, GlyphCode& code, Point& pen) {
        enum { kNew = 0, kNamed = 1, kSmall = 2, kSpaces = 3 };
        constexpr int kLast = 0x10;
        constexpr int kCached = 0x40;
        constexpr int kStore = 0x80;
        code = {};
        int value = reader.u8();
        if (value & 1) {
            useName(static_cast<std::size_t>(value >> 1), code);
            return true;
        }
        const int kind = value >> 1 & 3;
        const bool nothing = (value & 8) != 0;
        if (kind == kSpaces) {
            pen.x += (value >> 3) * pitch_;
            return false;
        }
        if (kind == kSmall) {
            value |= reader.u8() << 8;
            code.handle = value >> 3 & 0xFFF;
            code.cacheType = 2 + (value >> 15);
            return true;
        }
        code.last = (value & kLast) != 0;
        if (nothing) return false;
        code.cached = (value & kCached) != 0;
        code.store = (value & kStore) != 0;
        value |= static_cast<int>(reader.number(kind == kNew ? 2 : 1)) << 8;
        code.hasAdvance = (value >> 8 & 1) != 0;
        if (kind == kNamed) {
            useName(static_cast<std::size_t>(value >> 9), code);
            return true;
        }
        constexpr int kHasName = 0x20;
        code.handle = value >> 9 & 0xFFF;
        code.cacheType = value >> 21 & 3;
        if (value & kHasName) {
            const std::size_t name = reader.u8();
            if (name >= names_.size()) throw ProtocolError("The server used an unknown letter.");
            names_[name] = code.handle | code.cacheType << 12;
        }
        return true;
    }

    /**
     * Get the cache position of a letter from its short name.
     * @param name  The name.
     * @param code  Receives the position.
     */
    void useName(std::size_t name, GlyphCode& code) const {
        code.handle = names_[name] & 0xFFF;
        code.cacheType = names_[name] >> 12;
    }

    /**
     * Read the position of a letter. Some modes use the position of the last text.
     * @param reader  The source.
     * @param mode    The mode, from 0 to 3.
     * @param first   True for the first letter of a command.
     */
    void readPosition(WireReader& reader, int mode, bool first) {
        switch (mode) {
            case 0: {
                std::uint32_t value = reader.u8();
                if (value & 1) {
                    // glyph_ is the last letter, because the new one comes after the position.
                    position_.x += glyph_.size().width + signedBits(value, 1, 7);
                } else {
                    value |= reader.number(2) << 8;
                    position_ = {signedBits(value, 1, 12), signedBits(value, 13, 11)};
                    if (first) lineStep_ = position_.y - lastStart_.y;
                }
                break;
            }
            case 1:
                position_ = lastStart_;
                break;
            case 2:
                position_ = lastStart_;
                position_.x += static_cast<std::int8_t>(reader.u8());
                break;
            default:
                position_ = lastStart_;
                position_.y += lineStep_;
                break;
        }
        // The server keeps the positions in 12 and 11 bits.
        position_ = {signedBits(static_cast<std::uint32_t>(position_.x), 0, 12),
                     signedBits(static_cast<std::uint32_t>(position_.y), 0, 11)};
        if (first) lastStart_ = position_;
    }

    /**
     * Read a letter from the server or from the cache into glyph_.
     * @param work            The shared data.
     * @param code            The instructions.
     * @param widthIsAdvance  True if a new letter does not have a distance.
     */
    void readGlyph(Workspace& work, const GlyphCode& code, bool widthIsAdvance) {
        constexpr BlockSize kBlocks[] = {BlockSize::Bytes2048, BlockSize::Bytes512,
                                         BlockSize::Bytes128, BlockSize::Bytes32};
        const BlockSize block = kBlocks[code.cacheType];
        ObjectCache& cache = block == BlockSize::Bytes32 ? work.letters : work.cache;
        if (code.cached) {
            ObjectCache::Object object = cache.load(block, code.handle);
            glyph_ = {object.tag, std::move(object.data)};
            if (glyph_.rows.size() != rowsLength()) {
                throw ProtocolError("The server used an object of the cache as a letter.");
            }
            if (!code.hasAdvance) return;
            glyph_.setAdvance(work.reader.u16());
        } else {
            readNewGlyph(work.reader, code.hasAdvance);
            if (widthIsAdvance) glyph_.setAdvance(glyph_.widthAdvance());
            if (!code.store) return;
        }
        cache.store(block, code.handle, {glyph_.header, glyph_.rows});
    }

    /**
     * Read a letter that is not in the cache.
     * @param reader      The source.
     * @param hasAdvance  True if the header is complete.
     */
    void readNewGlyph(WireReader& reader, bool hasAdvance) {
        // A short header does not change the last byte.
        const std::size_t length = Glyph::kHeaderSize - (hasAdvance ? 0 : 1);
        glyph_.header = hasAdvance ? 0 : glyph_.header >> (8 * length) << (8 * length);
        const auto header = reader.take(length);
        for (std::size_t i = 0; i < length; ++i) {
            glyph_.header |= std::uint64_t{header[i]} << (8 * i);
        }
        glyph_.rows.clear();
        for (int y = 0; y < glyph_.size().height; ++y) {
            const auto row = reader.take(static_cast<std::size_t>(glyph_.rowBytes()));
            glyph_.rows.insert(glyph_.rows.end(), row.begin(), row.end());
        }
    }

    /** Get the number of bytes that the rows of glyph_ must have. */
    std::size_t rowsLength() const {
        return static_cast<std::size_t>(glyph_.rowBytes()) *
               static_cast<std::size_t>(glyph_.size().height);
    }

    std::uint8_t text_ = 0;
    std::uint8_t background_ = 0;
    int pitch_ = 0;
    Size size_;  ///< The size as the server sends it, which is one pixel smaller.
    Rect area_;
    bool complexClip_ = false;
    std::vector<Rect> clip_;
    std::array<int, 128> names_{};  ///< The handle and the cache type for each short name.
    Point position_;                ///< The last position that the server sent.
    Point lastStart_;               ///< The position of the first letter of the last text.
    int lineStep_ = 0;
    int line_ = 0;
    Glyph glyph_;
};

}  // namespace

std::unique_ptr<CommandGroup> makeTextCommands() { return std::make_unique<TextCommands>(); }

}  // namespace solidvnc::ica
