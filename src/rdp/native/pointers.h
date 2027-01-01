// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <cstdint>

#include "bitmap.h"
#include "pdu.h"
#include "share.h"
#include "solidvnc/base/session.h"

namespace solidvnc::rdp {

/** Decodes the shapes of the mouse pointer, and keeps them for the server. */
class PointerCache {
public:
    /** The forms of the message with a shape. */
    enum class Form {
        Color,  ///< 24 bits, and no field for this value.
        New,    ///< The message gives the number of bits.
        Large,  ///< The same, with longer lengths.
    };

    /**
     * Read a shape and keep it.
     * @param in       The message.
     * @param form     Its form.
     * @param palette  The colors for a shape with 8 bits.
     * @return The shape. An empty one hides the pointer.
     */
    const CursorImage& add(PduReader& in, Form form, const Palette& palette);

    /**
     * Get a shape again.
     * @param index  The index from the server.
     */
    const CursorImage& get(std::size_t index) const;

private:
    std::array<CursorImage, kPointerCacheSize> shapes_;
};

}  // namespace solidvnc::rdp
