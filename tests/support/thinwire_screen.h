// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <vector>

#include "solidvnc/base/stream.h"
#include "thinwire.h"

namespace solidvnc::test {

/** A decoder for drawing commands, with its picture and its events. */
class ThinwireScreen : public ica::ThinwireListener, private InputStream {
public:
    ThinwireScreen() : decoder_(*this, *this) {}

    /**
     * Do all of the commands.
     * @tparam Script  The class that makes the commands.
     * @param script   The commands.
     */
    template <class Script>
    void draw(const Script& script) {
        play(script.data());
    }

    /**
     * Get the color of a pixel.
     * @param x  The column.
     * @param y  The row.
     */
    Pixel pixel(int x, int y) const { return picture_.row(y)[x]; }

    /** Get the picture. */
    const Framebuffer& picture() const { return picture_; }

    void onScreen(Size size) override;
    void onPointer(const CursorImage& pointer) override { pointers.push_back(pointer); }
    void onAnswer(const ica::Bytes& answer) override { answers.push_back(answer); }

    std::vector<CursorImage> pointers;
    std::vector<ica::Bytes> answers;

private:
    /**
     * Do all of the commands.
     * @param data  The data of the picture channel.
     */
    void play(const ica::Bytes& data);

    /**
     * Give one byte each time, so that position_ is always correct.
     * @param out  Receives the byte.
     */
    std::size_t readSome(std::span<std::uint8_t> out) override;

    ica::Bytes data_;
    std::size_t position_ = 0;
    Framebuffer picture_;
    ica::Thinwire decoder_;
};

}  // namespace solidvnc::test
