// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "deflate_writer.h"

#include <new>

namespace solidvnc::rfb {

DeflateWriter::~DeflateWriter() {
    if (level_ >= 0) deflateEnd(&zlib_);
}

void DeflateWriter::compress(std::span<const std::uint8_t> data, int level, ByteWriter& out) {
    if (level_ < 0) {
        if (deflateInit(&zlib_, level) != Z_OK) throw std::bad_alloc();
        level_ = level;
    }
    zlib_.avail_in = 0;
    if (level != level_) {
        // zlib can write the end of the old data here.
        std::size_t size = 0;
        int result = Z_OK;
        do {
            size = out.size();
            zlib_.next_out = out.extend(1024);
            zlib_.avail_out = 1024;
            result = deflateParams(&zlib_, level, Z_DEFAULT_STRATEGY);
            out.truncate(size + 1024 - zlib_.avail_out);
        } while (result == Z_BUF_ERROR);
        level_ = level;
    }
    zlib_.next_in = const_cast<Bytef*>(data.data());
    zlib_.avail_in = static_cast<uInt>(data.size());
    do {
        const std::size_t size = out.size();
        const std::size_t room = zlib_.avail_in / 4 + 256;
        zlib_.next_out = out.extend(room);
        zlib_.avail_out = static_cast<uInt>(room);
        deflate(&zlib_, Z_SYNC_FLUSH);
        out.truncate(size + room - zlib_.avail_out);
    } while (zlib_.avail_out == 0);
}

}  // namespace solidvnc::rfb
