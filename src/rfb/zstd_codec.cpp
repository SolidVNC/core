// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "zstd_codec.h"

#include <algorithm>
#include <bit>
#include <new>

#include <zstd.h>
#include <zstd_errors.h>

#include "solidvnc/base/error.h"

namespace solidvnc::rfb {
namespace {

/** Decompresses zstd data. */
class ZstdExpander final : public Expander {
public:
    /**
     * Make an expander.
     * @param windowLog  The largest window to accept, as a power of 2.
     */
    explicit ZstdExpander(int windowLog) : zstd_(ZSTD_createDCtx()) {
        if (zstd_ == nullptr) throw std::bad_alloc();
        ZSTD_DCtx_setParameter(zstd_, ZSTD_d_windowLogMax, windowLog);
    }
    ~ZstdExpander() override { ZSTD_freeDCtx(zstd_); }
    ZstdExpander(const ZstdExpander&) = delete;
    ZstdExpander& operator=(const ZstdExpander&) = delete;

    std::size_t expand(std::span<const std::uint8_t>& input,
                       std::span<std::uint8_t> output) override {
        ZSTD_inBuffer in{input.data(), input.size(), 0};
        ZSTD_outBuffer out{output.data(), output.size(), 0};
        const std::size_t code = ZSTD_decompressStream(zstd_, &out, &in);
        if (ZSTD_isError(code)) {
            if (ZSTD_getErrorCode(code) == ZSTD_error_memory_allocation) throw std::bad_alloc();
            throw ProtocolError("The compressed data is not correct.");
        }
        input = input.subspan(in.pos);
        return out.pos;
    }

    void reset() override { ZSTD_DCtx_reset(zstd_, ZSTD_reset_session_only); }

private:
    ZSTD_DCtx* zstd_;
};

}  // namespace

int windowLogFor(std::uint64_t memory) {
    const int log = static_cast<int>(std::bit_width(memory / 2)) - 1;
    return log < kMinWindowLog ? 0 : std::min(log, kMaxWindowLog);
}

std::unique_ptr<Expander> makeZstdExpander(int windowLog) {
    return std::make_unique<ZstdExpander>(windowLog);
}

ZstdWriter::~ZstdWriter() { ZSTD_freeCCtx(zstd_); }

void ZstdWriter::compress(std::span<const std::uint8_t> data, int level, int windowLog,
                          ByteWriter& out) {
    if (zstd_ == nullptr) {
        zstd_ = ZSTD_createCCtx();
        if (zstd_ == nullptr) throw std::bad_alloc();
    }
    if (level != level_ || windowLog != windowLog_) {
        // A frame has one level and one window.
        finish(out);
        ZSTD_CCtx_setParameter(zstd_, ZSTD_c_compressionLevel, level);
        ZSTD_CCtx_setParameter(zstd_, ZSTD_c_windowLog, windowLog);
        level_ = level;
        windowLog_ = windowLog;
    }
    write(data, false, out);
}

void ZstdWriter::finish(ByteWriter& out) {
    if (level_ != 0) write({}, true, out);
    level_ = 0;
}

void ZstdWriter::write(std::span<const std::uint8_t> data, bool last, ByteWriter& out) {
    ZSTD_inBuffer in{data.data(), data.size(), 0};
    std::size_t left = 0;
    do {
        const std::size_t size = out.size();
        const std::size_t room = (in.size - in.pos) / 4 + 256;
        ZSTD_outBuffer part{out.extend(room), room, 0};
        left = ZSTD_compressStream2(zstd_, &part, &in, last ? ZSTD_e_end : ZSTD_e_flush);
        out.truncate(size + part.pos);
        // The settings are correct, thus only the memory can cause an error.
        if (ZSTD_isError(left)) throw std::bad_alloc();
    } while (left != 0);
}

}  // namespace solidvnc::rfb
