// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "graphics_channel.h"

#include <cstdio>
#include <cstdlib>

namespace solidvnc::rdp {
namespace {

/** The largest message before its decompression. */
constexpr std::size_t kMaxGraphicsMessage = 64 * 1024 * 1024;

/** The maximum number of pixels in the cache: 100 MB (MS-RDPEGFX 3.3.1.4). */
constexpr std::uint64_t kMaxStoredPixels = 25 * 1024 * 1024;

/** The surfaces together can have this number of times the pixels of the largest screen. */
constexpr std::uint64_t kMaxScreens = 4;

/** The maximum number of progressive pictures of one surface. */
constexpr std::size_t kMaxProgressive = 256;

/** Stop because of a message that is not correct. */
[[noreturn]] void fail() { throw ProtocolError("A graphics message of the RDP server is not correct."); }

/**
 * Read an area, and examine it.
 * @param in    The left, top, right and bottom sides. The last two are outside.
 * @param size  The size of the picture that must contain the area.
 */
Rect readArea(PduReader& in, Size size) {
    const int left = in.u16();
    const int top = in.u16();
    const int right = in.u16();
    const int bottom = in.u16();
    const Rect area{left, top, right - left, bottom - top};
    if (!area.fitsIn(size)) fail();
    return area;
}

/**
 * Read a position.
 * @param in  The position.
 */
Point readPoint(PduReader& in) {
    const int x = in.u16();
    return {x, in.u16()};
}

/**
 * Get the full area of a picture.
 * @param picture  The picture.
 */
Rect allOf(const Framebuffer& picture) {
    return {0, 0, picture.size().width, picture.size().height};
}

}  // namespace

/** The types of the messages (MS-RDPEGFX 2.2.1.5). */
enum class GraphicsChannel::Command : std::uint16_t {
    DrawPicture = 1,
    DrawProgressive = 2,
    DeleteProgressive = 3,
    Fill = 4,
    CopySurface = 5,
    Store = 6,
    Restore = 7,
    RemoveStored = 8,
    CreateSurface = 9,
    DeleteSurface = 10,
    StartFrame = 11,
    EndFrame = 12,
    ConfirmFrame = 13,
    ResetScreen = 14,
    ShowSurface = 15,
    OfferFunctions = 18,
    SelectFunctions = 19,
};

GraphicsChannel::GraphicsChannel(DynamicChannels& channels, Screen& screen, std::uint64_t maxPixels)
    : DynamicChannel(channels, "Microsoft::Windows::RDS::Graphics", kMaxGraphicsMessage),
      screen_(screen),
      maxPixels_(maxPixels) {}

void GraphicsChannel::opened() {
    constexpr std::uint32_t kVersion8 = 0x00080004;  // The later versions add only H.264.
    PduWriter out;
    out.le16(static_cast<std::uint32_t>(Command::OfferFunctions)).le16(0).le32(8 + 2 + 12);
    out.le16(1).le32(kVersion8).le32(4).le32(0);
    send(out.data());
}

void GraphicsChannel::close() noexcept {
    surfaces_.clear();
    stored_.clear();
    surfacePixels_ = storedPixels_ = 0;
    bulk_ = {};
    clear_ = {};
}

void GraphicsChannel::useMessage(PduReader message) {
    constexpr std::size_t kHeader = 8;
    for (PduReader in(bulk_.decode(message.rest())); in.left() > 0;) {
        const auto command = static_cast<Command>(in.u16());
        in.skip(2);
        const std::size_t size = in.u32();
        if (size < kHeader) fail();
        useCommand(command, in.part(size - kHeader));
    }
}

void GraphicsChannel::useCommand(Command command, PduReader in) {
    if (const char* const path = std::getenv("TRACE_FILE")) {
        if (std::FILE* const file = std::fopen(path, "ab")) {
            const std::uint32_t head[2] = {static_cast<std::uint32_t>(command),
                                           static_cast<std::uint32_t>(in.left())};
            std::fwrite(head, 1, sizeof head, file);
            std::fwrite(in.rest().data(), 1, in.left(), file);
            std::fclose(file);
        }
    }
    std::fprintf(stderr, "trace %d encoding %d bytes %d\n", static_cast<int>(command),
                 in.left() > 4 && command == Command::DrawPicture ? in.rest()[2] : 0,
                 static_cast<int>(in.left()));
    switch (command) {
        case Command::DrawPicture: drawPicture(in); break;
        case Command::DrawProgressive: drawProgressive(in); break;
        case Command::DeleteProgressive: {
            Surface& target = surface(in);
            target.progressive.erase(in.u32());
            break;
        }
        case Command::Fill: fillAreas(in); break;
        case Command::CopySurface: copySurface(in); break;
        case Command::Store: store(in); break;
        case Command::Restore: restore(in); break;
        case Command::RemoveStored: removeStored(in.u16()); break;
        case Command::CreateSurface: createSurface(in); break;
        case Command::DeleteSurface: {
            const auto found = surfaces_.find(in.u16());
            if (found == surfaces_.end()) break;
            surfacePixels_ -= found->second.picture.size().area();
            surfaces_.erase(found);
            break;
        }
        case Command::EndFrame:
            showFrame();
            confirmFrame(in.u32());
            break;
        case Command::ResetScreen: resetScreen(in); break;
        case Command::ShowSurface: {
            Surface& target = surface(in);
            in.skip(2);
            const std::uint32_t x = in.u32();
            const std::uint32_t y = in.u32();
            if (x > 0xFFFF || y > 0xFFFF) fail();
            target.position = {static_cast<int>(x), static_cast<int>(y)};
            target.damage = {allOf(target.picture)};
            break;
        }
        default: break;  // The other messages need no action.
    }
}

GraphicsChannel::Surface& GraphicsChannel::surface(PduReader& in) {
    const auto found = surfaces_.find(in.u16());
    if (found == surfaces_.end()) fail();
    return found->second;
}

void GraphicsChannel::createSurface(PduReader in) {
    const std::uint16_t id = in.u16();
    const Point corner = readPoint(in);
    const Size size{corner.x, corner.y};
    if (surfaces_.contains(id)) fail();
    if (size.area() > maxPixels_ || surfacePixels_ + size.area() > maxPixels_ * kMaxScreens) {
        throw LimitError("The RDP server uses too much memory for its pictures.");
    }
    surfacePixels_ += size.area();
    surfaces_[id].picture.resize(size);
}

void GraphicsChannel::resetScreen(PduReader in) {
    constexpr std::uint32_t kMaxSize = 32766;
    const std::uint32_t width = in.u32();
    const std::uint32_t height = in.u32();
    if (width > kMaxSize || height > kMaxSize) fail();
    screen_.resize({static_cast<int>(width), static_cast<int>(height)});
}

void GraphicsChannel::drawPicture(PduReader in) {
    /** The encodings (MS-RDPEGFX 2.2.2.1). */
    enum class Encoding : std::uint16_t { Plain = 0, RemoteFx = 3, Clear = 8, Planar = 10, Alpha = 12 };
    Surface& target = surface(in);
    const auto encoding = static_cast<Encoding>(in.u16());
    in.skip(1);  // The screen does not use the alpha values.
    const Rect area = readArea(in, target.picture.size());
    const ByteView data = in.take(in.u32());
    if (area.empty()) return;
    SurfaceDecoder* decoder = nullptr;
    switch (encoding) {
        case Encoding::Plain: decoder = &plain_; break;
        case Encoding::RemoteFx: decoder = &remoteFx_; break;
        case Encoding::Clear: decoder = &clear_; break;
        case Encoding::Planar: decoder = &planar_; break;
        case Encoding::Alpha: return;
        default: throw ProtocolError("The RDP server used a refused picture encoding.");
    }
    decoder->draw(data, area, target.picture, target.damage);
}

void GraphicsChannel::drawProgressive(PduReader in) {
    Surface& target = surface(in);
    in.skip(2);  // The encoding.
    const std::uint32_t id = in.u32();
    in.skip(1);  // The screen does not use the alpha values.
    target.progressive[id].draw(in.take(in.u32()), allOf(target.picture), target.picture,
                                target.damage);
    // A tile needs two times the memory of its pixels, thus the server cannot have too many.
    std::size_t tiles = 0;
    for (const auto& [other, decoder] : target.progressive) tiles += decoder.tileCount();
    const std::uint64_t largest = target.picture.size().area() / kTileValues + kMaxProgressive;
    if (target.progressive.size() > kMaxProgressive || tiles > largest * kMaxScreens) {
        throw LimitError("The RDP server uses too much memory for its pictures.");
    }
}

void GraphicsChannel::fillAreas(PduReader in) {
    Surface& target = surface(in);
    const Pixel color = in.u32() & 0xFFFFFF;
    for (int count = in.u16(); count > 0; --count) {
        const Rect area = readArea(in, target.picture.size());
        target.picture.fill(area, color);
        target.damage.push_back(area);
    }
}

void GraphicsChannel::copySurface(PduReader in) {
    Surface& source = surface(in);
    Surface& target = surface(in);
    const Rect from = readArea(in, source.picture.size());
    const Size size = target.picture.size();
    for (int count = in.u16(); count > 0; --count) {
        const Point to = readPoint(in);
        const Rect area =
            Rect{to.x, to.y, from.width, from.height}.intersect({0, 0, size.width, size.height});
        if (area.empty()) continue;
        if (&source == &target) {
            target.picture.copy(area, {from.x, from.y});
        } else {
            for (int y = 0; y < area.height; ++y) {
                std::copy_n(source.picture.row(from.y + y) + from.x, area.width,
                            target.picture.row(area.y + y) + area.x);
            }
        }
        target.damage.push_back(area);
    }
}

void GraphicsChannel::store(PduReader in) {
    Surface& source = surface(in);
    in.skip(8);  // The key is for a cache that the client keeps after the session.
    const std::uint16_t slot = in.u16();
    const Rect area = readArea(in, source.picture.size());
    const Size size{area.width, area.height};
    removeStored(slot);
    if (storedPixels_ + size.area() > kMaxStoredPixels) {
        throw LimitError("The RDP server uses too much memory for its pictures.");
    }
    storedPixels_ += size.area();
    Stored& target = stored_[slot];
    target.size = size;
    target.pixels.reserve(static_cast<std::size_t>(size.area()));
    for (int y = area.y; y < area.y + area.height; ++y) {
        const Pixel* const row = source.picture.row(y) + area.x;
        target.pixels.insert(target.pixels.end(), row, row + area.width);
    }
}

void GraphicsChannel::restore(PduReader in) {
    const auto found = stored_.find(in.u16());
    if (found == stored_.end()) fail();
    const Stored& source = found->second;
    Surface& target = surface(in);
    for (int count = in.u16(); count > 0; --count) {
        const Point to = readPoint(in);
        const Rect area = copyPixels(source.pixels.data(),
                                     {to.x, to.y, source.size.width, source.size.height},
                                     allOf(target.picture), target.picture);
        if (!area.empty()) target.damage.push_back(area);
    }
}

void GraphicsChannel::removeStored(std::uint16_t slot) {
    const auto found = stored_.find(slot);
    if (found == stored_.end()) return;
    storedPixels_ -= found->second.size.area();
    stored_.erase(found);
}

void GraphicsChannel::showFrame() {
    const Size size = screen_.size();
    for (auto& [id, item] : surfaces_) {
        if (item.position) {
            const Point corner = *item.position;
            for (const Rect& changed : item.damage) {
                const Rect area =
                    Rect{corner.x + changed.x, corner.y + changed.y, changed.width, changed.height}
                        .intersect({0, 0, size.width, size.height});
                if (area.empty()) continue;
                screen_.draw(item.picture.row(area.y - corner.y) + (area.x - corner.x),
                             item.picture.size().width, area);
            }
        }
        item.damage.clear();
    }
}

void GraphicsChannel::confirmFrame(std::uint32_t frame) {
    constexpr std::uint32_t kNoQueue = 0;  // The client does not measure its queue.
    PduWriter out;
    out.le16(static_cast<std::uint32_t>(Command::ConfirmFrame)).le16(0).le32(8 + 12);
    send(out.le32(kNoQueue).le32(frame).le32(++frames_).data());
}

}  // namespace solidvnc::rdp
