// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The screens in the messages for a new desktop size.
#pragma once

#include "messages.h"
#include "solidvnc/base/byte_reader.h"
#include "solidvnc/base/byte_writer.h"
#include "solidvnc/base/session.h"

namespace solidvnc::rfb {

/**
 * Read one screen.
 * @param reader  The source.
 */
inline Monitor readMonitor(ByteReader& reader) {
    Monitor monitor;
    monitor.id = reader.u32();
    monitor.area.x = reader.u16();
    monitor.area.y = reader.u16();
    monitor.area.width = reader.u16();
    monitor.area.height = reader.u16();
    monitor.flags = reader.u32();
    return monitor;
}

/**
 * Write one screen.
 * @param out      The destination.
 * @param monitor  The screen.
 */
inline void putMonitor(ByteWriter& out, const Monitor& monitor) {
    out.u32(monitor.id).u16(clampToU16(monitor.area.x)).u16(clampToU16(monitor.area.y));
    out.u16(clampToU16(monitor.area.width)).u16(clampToU16(monitor.area.height));
    out.u32(monitor.flags);
}

}  // namespace solidvnc::rfb
