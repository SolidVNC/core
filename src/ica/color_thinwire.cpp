// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// docs/thinwire.md describes the commands.
#include "color_thinwire.h"

#include <algorithm>

#include "pixel_line.h"
#include "solidvnc/base/error.h"

namespace solidvnc::ica {
namespace {

/** The commands of the format. */
enum ColorCommand : int {
    kPointer = 0x91,
    kHidePointer = 0x92,
    kNoClip = 0x93,
    kClipRectangle = 0x94,
    kClipArea = 0x95,
    kSolidBrush = 0x96,
    kPatternBrush = 0x97,
    kTextMode = 0x98,
    kTextColor = 0x99,
    kTextBackground = 0x9A,
    kPalette = 0x9B,
    kFill = 0x9C,
    kFillNewColor = 0x9D,
    kFillAll = 0x9E,
    kFillAllNewColor = 0x9F,
    kPicturePart = 0xA0,
    kWholePicture = 0xA1,
    kCopyArea = 0xA2,
    kOperation = 0xA3,
    kText = 0xA4,
    kPath = 0xA5,
    kObject = 0xA6,
    kObjectNoDisk = 0xA7,
    kMoreObject = 0xA8,
    kMoreObjectNoDisk = 0xA9,
    kPurge = 0xAD,
    kStopwatchStart = 0xAE,
    kStopwatchEnd = 0xAF,
    kRecoveryMark = 0xB0,
    kSaveArea = 0xB1,
    kRestoreArea = 0xB2,
    kForgetArea = 0xB3,
    kNewSurface = 0xB4,
    kDeleteSurface = 0xB5,
    kSelectSurface = 0xB6,
    kShowPointer = 0xBC,
    kFrameEnd = 0xBE,
};

/** The answers to the server. */
enum Answer : std::uint8_t {
    kStopwatchAnswer = 0x14,
    kScreenAnswer = 0x15,
};

/** The flags of a command that uses a picture. */
enum PictureFlag : int {
    kHasPalette = 0x01,
    kHasPart = 0x02,
    kFromSurface = 0x04,
};

/** The maximum number of pixels of all hidden surfaces and saved areas. */
constexpr std::uint64_t kMaxHiddenPixels = std::uint64_t{1} << 26;

/**
 * Get a color from three bytes: red, green and blue.
 * @param value  The bytes as a little-endian number.
 */
constexpr Pixel fromRedFirst(std::uint32_t value) {
    return (value & 0xFF) << 16 | (value & 0xFF00) | value >> 16;
}

/** Make the colors for a picture that comes without colors, before the server sends a palette. */
std::array<Pixel, 256> initialPalette() {
    std::array<Pixel, 256> palette;
    palette.fill(0xFFFFFF);
    palette[0] = 0;
    return palette;
}

}  // namespace

// --- Commands ---

ColorThinwire::ColorThinwire(WireReader& reader, ThinwireListener& listener)
    : reader_(reader),
      listener_(listener),
      palette_(initialPalette()),
      surface_(&surfaces_[kScreen]) {}

void ColorThinwire::run(int number) {
    // These commands have only data, or do only one thing.
    constexpr std::size_t kRecoveryBytes = 20;
    constexpr std::size_t kFrameEndBytes = 1;
    Surface& to = *surface_;
    switch (number) {
        case kColorScreen: return readScreen();
        case kPointer: return readPointer();
        case kHidePointer: return listener_.onPointer({});
        case kShowPointer: return listener_.onPointer(pointer_);
        case kNoClip: return to.clip.clear();
        case kClipRectangle: return to.clip.assign(1, readArea());
        case kClipArea: return readClipArea();
        case kSolidBrush: to.brush = ColorBrush::solid(readColor()); return;
        case kPatternBrush: return readPatternBrush();
        case kTextMode: to.opaqueText = !to.opaqueText; return;
        case kTextColor: to.textColor = readColor(); return;
        case kTextBackground: to.textBackground = readColor(); return;
        case kPalette: return readPalette();
        case kFillNewColor:
            to.fillColor = readColor();
            [[fallthrough]];
        case kFill: return fill(readArea(), to.fillColor);
        case kFillAllNewColor:
            to.fillColor = readColor();
            [[fallthrough]];
        case kFillAll: {
            const ColorBrush brush = ColorBrush::solid(to.fillColor);
            return to.canvas.draw(readArea(), kCopyPattern, &brush);
        }
        case kPicturePart: return showPicture(true);
        case kWholePicture: return showPicture(false);
        case kCopyArea: return copyArea();
        case kOperation: return drawPicture();
        case kText: return drawText();
        case kPath: return drawPath();
        // The commands also tell if the client can keep the object on its disk. This client does not.
        case kObject:
        case kObjectNoDisk: return objects_.add(reader_);
        case kMoreObject:
        case kMoreObjectNoDisk: return objects_.extend(reader_);
        case kPurge: return objects_.purge(reader_);
        case kStopwatchStart: stopwatches_[reader_.u16()] = Clock::now(); return;
        case kStopwatchEnd: return answerStopwatch();
        case kRecoveryMark: return reader_.skip(kRecoveryBytes);
        case kSaveArea: return saveArea();
        case kRestoreArea: return restoreArea();
        case kForgetArea: saved_.erase(reader_.u8()); return;
        case kNewSurface: return createSurface();
        case kDeleteSurface: return deleteSurface();
        case kSelectSurface: return selectSurface(reader_.variable());
        case kFrameEnd: return reader_.skip(kFrameEndBytes);
        default: throw ProtocolError("The server sent an unknown drawing command.");
    }
}

std::vector<Rect> ColorThinwire::render(Framebuffer& picture) {
    ColorCanvas& screen = surfaces_.at(kScreen).canvas;
    std::vector<Rect> damage = screen.takeDamage();
    for (const Rect& area : damage) {
        for (int y = area.y; y < area.y + area.height; ++y) {
            std::copy_n(screen.row(y) + area.x, area.width, picture.row(y) + area.x);
        }
    }
    return damage;
}

void ColorThinwire::readScreen() {
    enum { kColors15 = 4, kColors24 = 5 };
    const int version = reader_.u8();
    const std::uint32_t key = reader_.u32();
    const int colors = reader_.u8();
    if (colors != kColors15 && colors != kColors24) {
        throw ProtocolError("The server selected an unknown number of colors.");
    }
    trueColor_ = colors == kColors24;
    const Size size = reader_.size();
    if (size.area() == 0) throw ProtocolError("The server sent a screen without a size.");
    const std::uint32_t memoryBits = reader_.variable();
    const std::uint32_t countBits = reader_.variable();
    const std::uint32_t largest = reader_.variable();
    reader_.variable();  // The smallest object that the client can keep on its disk.
    reader_.variable();  // The start value for the numbers of the recovery marks.
    if (version >= 3) {
        const std::size_t more = reader_.u16();
        reader_.u16();  // The length of the command without these bytes.
        reader_.skip(more);
    }

    listener_.onScreen(size);
    objects_ = ObjectRing(memoryBits, countBits, largest);
    palette_ = initialPalette();
    saved_.clear();
    stopwatches_.clear();
    surfaces_.clear();
    surface_ = &surfaces_[kScreen];
    surface_->canvas = ColorCanvas(size);
    surface_->canvas.damageAll();

    Bytes answer{kScreenAnswer};
    putNumber(answer, key, 4);
    listener_.onAnswer(answer);
}

void ColorThinwire::readPointer() {
    enum { kMasksOnly = 0x01 };
    const int flags = reader_.u8();
    const Point hotspot = reader_.position();
    std::optional<ColorRaster> colors;
    if (!(flags & kMasksOnly)) colors = loadPicture(readPictureObject(reader_.u8()));
    const ColorBitmap masks = ColorBitmap::read(objects_.get(reader_.u16()));
    if (!masks.indexes) throw ProtocolError("The mask of a pointer has colors.");
    // Without colors, the second mask is below the first one.
    Size size = masks.size();
    if (!colors) size.height /= 2;
    if (colors && (colors->size().width != size.width || colors->size().height != size.height)) {
        throw ProtocolError("The mask of a pointer has an incorrect size.");
    }

    pointer_ = {size, hotspot, {}};
    pointer_.pixels.reserve(static_cast<std::size_t>(size.area()));
    for (int y = 0; y < size.height; ++y) {
        const std::uint8_t* keep = masks.indexes->row(y);
        for (int x = 0; x < size.width; ++x) {
            if (colors) {
                pointer_.pixels.push_back(keep[x] ? 0 : colors->row(y)[x] | 0xFF000000);
            } else {
                const std::uint8_t* invert = masks.indexes->row(y + size.height);
                pointer_.pixels.push_back(maskedPixel(keep[x] != 0, invert[x] != 0));
            }
        }
    }
    listener_.onPointer(pointer_);
}

// --- Areas and brushes ---

void ColorThinwire::readClipArea() {
    const Point start = readPosition();
    ObjectReader object = loadObject(reader_.u16(), ObjectType::Rectangles);
    const Size first = object.size();
    std::vector<Rect> clip{{start.x, start.y, first.width, first.height}};
    Point position = start;
    for (std::uint32_t more = object.variable() + 1; more > 0; --more) {
        const Point distance = object.distance();
        position = WireReader::checked({position.x + distance.x, position.y + distance.y});
        const Size size = object.size();
        clip.push_back({position.x, position.y, size.width, size.height});
    }
    surface_->clip = std::move(clip);
}

void ColorThinwire::readPatternBrush() {
    const int flags = reader_.u8();
    ColorBrush brush;
    brush.tile = loadPicture(readPictureObject(flags));
    if (brush.tile.size().area() == 0) throw ProtocolError("The server sent an empty pattern.");
    if (flags & kHasPart) {
        // The position is a pixel of the tile. It is the first pixel of the screen.
        const Point origin = reader_.position();
        brush.origin = {-origin.x, -origin.y};
    }
    surface_->brush = std::move(brush);
}

template <class Draw>
void ColorThinwire::forEachPart(const Rect& area, Draw draw) const {
    if (surface_->clip.empty()) return draw(area);
    for (const Rect& limit : surface_->clip) {
        const Rect part = area.intersect(limit);
        if (!part.empty()) draw(part);
    }
}

void ColorThinwire::fill(const Rect& area, Pixel color) {
    const ColorBrush brush = ColorBrush::solid(color);
    forEachPart(area, [&](const Rect& part) {
        surface_->canvas.draw(part, kCopyPattern, &brush);
    });
}

void ColorThinwire::copyArea() {
    const RasterOp op(reader_.u8());
    const Rect source = readArea();
    const Point to = readPosition();
    std::vector<Rect> targets;
    forEachPart({to.x, to.y, source.width, source.height},
                [&](const Rect& part) { targets.push_back(part); });
    surface_->canvas.copy(targets, {source.x - to.x, source.y - to.y}, op, &surface_->brush);
}

void ColorThinwire::saveArea() {
    const std::uint8_t number = reader_.u8();
    const Rect area = readArea();
    checkHiddenPixels({area.width, area.height});
    saved_[number] = {{area.x, area.y}, surface_->canvas.grab(area)};
}

void ColorThinwire::restoreArea() {
    const auto found = saved_.find(reader_.u8());
    if (found == saved_.end()) throw ProtocolError("The server used an area that it did not save.");
    const auto& [corner, pixels] = found->second;
    surface_->canvas.draw({corner.x, corner.y, pixels.size().width, pixels.size().height},
                          kCopySource, nullptr, &pixels);
    saved_.erase(found);
}

// --- Pictures ---

ColorThinwire::PictureObject ColorThinwire::readPictureObject(int flags) {
    PictureObject object;
    if (flags & kHasPalette) object.palette = reader_.u16();
    object.pixels = reader_.u16();
    return object;
}

ColorRaster ColorThinwire::loadPicture(const PictureObject& object) const {
    ColorBitmap bitmap = ColorBitmap::read(objects_.get(object.pixels));
    return std::move(bitmap).paint(object.palette ? loadPalette(*object.palette) : palette_);
}

std::array<Pixel, 256> ColorThinwire::loadPalette(std::uint32_t object) const {
    std::array<Pixel, 256> palette = palette_;
    ObjectReader reader(objects_.get(object));
    const ObjectType type{reader.u8()};
    if (type != ObjectType::Palette && type != ObjectType::PaletteMap) {
        throw ProtocolError("The server used an object that is not a palette.");
    }
    const std::size_t count = std::size_t{reader.u8()} + 1;
    for (std::size_t i = 0; i < count; ++i) {
        palette[i] = type == ObjectType::Palette ? fromRedFirst(reader.u24()) : palette_[reader.u8()];
    }
    return palette;
}

void ColorThinwire::readPalette() {
    const std::size_t first = reader_.u8();
    ObjectReader object = loadObject(reader_.u16(), ObjectType::Palette);
    const std::size_t count = std::size_t{object.u8()} + 1;
    for (std::size_t i = first; i < std::min(first + count, palette_.size()); ++i) {
        palette_[i] = fromRedFirst(object.u24());
    }
}

ObjectReader ColorThinwire::loadObject(std::uint32_t object, ObjectType type) const {
    ObjectReader reader(objects_.get(object));
    if (ObjectType{reader.u8()} != type) {
        throw ProtocolError("The server used an object of an incorrect type.");
    }
    return reader;
}

void ColorThinwire::showPicture(bool partial) {
    std::optional<Rect> part;
    if (partial) part = readPart();
    const ColorRaster pixels = loadPicture({{}, reader_.u16()});
    const Point to = readPosition();
    const Rect from = part.value_or(Rect{0, 0, pixels.size().width, pixels.size().height});
    surface_->canvas.draw({to.x, to.y, from.width, from.height}, kCopySource, nullptr, &pixels,
                          {from.x, from.y});
}

void ColorThinwire::drawPicture() {
    const RasterOp op(reader_.u8());
    ColorCanvas& canvas = surface_->canvas;
    const ColorBrush* brush = &surface_->brush;
    if (!op.usesSource()) {
        return forEachPart(readArea(), [&](const Rect& part) { canvas.draw(part, op, brush); });
    }
    const int flags = reader_.u8();
    ColorRaster pixels;
    Rect from;
    if (flags & kFromSurface) {
        const auto source = surfaces_.find(reader_.u16());
        if (source == surfaces_.end()) throw ProtocolError("The server used an unknown surface.");
        const ColorCanvas& other = source->second.canvas;
        from = {0, 0, other.size().width, other.size().height};
        if (flags & kHasPart) from = readPart().intersect(from);
        if (from.empty()) from = {};  // The part is not on the surface.
        // The source can be the same surface as the target, thus copy the pixels.
        pixels = other.grab(from);
        from = {0, 0, from.width, from.height};
    } else {
        pixels = loadPicture(readPictureObject(flags));
        from = {0, 0, pixels.size().width, pixels.size().height};
        if (flags & kHasPart) from = readPart();
    }
    const Point to = readPosition();
    forEachPart({to.x, to.y, from.width, from.height}, [&](const Rect& part) {
        canvas.draw(part, op, brush, &pixels, {from.x + part.x - to.x, from.y + part.y - to.y});
    });
}

// --- Text and lines ---

void ColorThinwire::drawText() {
    const Rect background = readArea();
    const int count = reader_.u8() + 1;
    Point pen = readPosition();
    if (surface_->opaqueText) fill(background, surface_->textBackground);
    for (int i = 0; i < count; ++i) {
        ObjectReader glyph = loadObject(reader_.u16(), ObjectType::Glyph);
        Size size = glyph.size();
        ++size.width;
        ++size.height;
        const Point offset = glyph.distance();
        const Point gap = glyph.distance();
        // The gap is before the letter. The first letter has the position of the command.
        if (i > 0) pen = WireReader::checked({pen.x + gap.x, pen.y + gap.y});
        const auto mask = glyph.take(static_cast<std::size_t>((size.width + 7) / 8) *
                                     static_cast<std::size_t>(size.height));
        const Rect area{pen.x + offset.x, pen.y + offset.y, size.width, size.height};
        forEachPart(area, [&](const Rect& part) {
            surface_->canvas.stencil(area, part, mask, surface_->textColor);
        });
        pen.x += size.width;
    }
}

void ColorThinwire::drawPath() {
    enum { kTypeMask = 0x07, kSteps = 0, kPoints = 1, kHasOperation = 0x08, kHasColor = 0x10 };
    const int flags = reader_.u8();
    if (flags & kHasColor) surface_->lineColor = readColor();
    if (flags & kHasOperation) surface_->lineOperation = penOperation(reader_.u8() & 0xF);
    const Point start = readPosition();
    ObjectReader path(objects_.get(reader_.u16()));
    path.u8();  // The type, which is also in the flags.
    switch (flags & kTypeMask) {
        case kSteps: return drawSteps(path, start);
        case kPoints: {
            Point from = start;
            for (int count = path.u16() + 1; count > 0; --count) {
                const Point distance = path.distance();
                const Point to = WireReader::checked({from.x + distance.x, from.y + distance.y});
                drawLine(from, to);
                from = to;
            }
            return;
        }
        default: throw ProtocolError("The server sent an unknown type of line.");
    }
}

void ColorThinwire::drawSteps(ObjectReader& path, Point position) {
    enum { kLengthMask = 0x3F, kCorner = 0x40, kVisible = 0x80 };
    /** The step to the next pixel, and the step that goes around a corner. */
    struct Direction {
        Point step;
        Point corner;
    };
    constexpr Point kUp{0, -1}, kDown{0, 1}, kLeft{-1, 0}, kRight{1, 0};
    constexpr Direction kDirections[16] = {
        {kRight, kUp},    {{1, -1}, kDown},   {{1, -1}, kLeft},  {kUp, kRight},
        {kUp, kLeft},     {{-1, -1}, kRight}, {{-1, -1}, kDown}, {kLeft, kUp},
        {kLeft, kDown},   {{-1, 1}, kUp},     {{-1, 1}, kRight}, {kDown, kLeft},
        {kDown, kRight},  {{1, 1}, kLeft},    {{1, 1}, kUp},     {kRight, kDown},
    };
    unsigned direction = 0;
    for (int groups = path.u8() + 1; groups > 0; --groups) {
        direction += path.u8();
        const auto& [step, corner] = kDirections[direction % std::size(kDirections)];
        for (int lines = path.u8() + 1; lines > 0; --lines) {
            const int flags = path.u8();
            std::uint32_t length = flags & kLengthMask;
            if (length == 0) length = path.variable();
            // No line is longer than the coordinates permit.
            const int distance = static_cast<int>(std::min(length, 1U << 24));
            if (flags & kCorner) position = {position.x + corner.x, position.y + corner.y};
            const Point end = WireReader::checked(
                {position.x + step.x * distance, position.y + step.y * distance});
            if (flags & kVisible) drawLine(position, end);
            position = end;
        }
    }
}

void ColorThinwire::drawLine(Point from, Point to) {
    const PixelLine line({from.x * kPixelSteps, from.y * kPixelSteps},
                         {to.x * kPixelSteps, to.y * kPixelSteps});
    if (line.count() == 0) return;
    ColorCanvas& canvas = surface_->canvas;
    const RasterOp op = surface_->lineOperation;
    const Rect visible{0, 0, canvas.size().width, canvas.size().height};
    forEachPart(line.bounds(), [&](const Rect& part) {
        if (line.straight()) {
            const ColorBrush brush = ColorBrush::solid(surface_->lineColor);
            return canvas.draw(part, op, &brush);
        }
        const Rect area = part.intersect(visible);
        if (area.empty()) return;
        const auto [first, last] = line.within(area);
        for (int i = first; i < last; ++i) {
            const Point point = line.at(i);
            if (!Rect{point.x, point.y, 1, 1}.intersect(area).empty()) {
                canvas.plot(point, op, surface_->lineColor);
            }
        }
        canvas.damage(area);
    });
}

// --- Surfaces ---

void ColorThinwire::createSurface() {
    const std::uint32_t number = reader_.variable();
    const Size size = reader_.size();
    if (number == kScreen) throw ProtocolError("The server made a surface with an incorrect number.");
    checkHiddenPixels(size);
    Surface surface;
    surface.canvas = ColorCanvas(size);
    surface_ = &surfaces_.insert_or_assign(number, std::move(surface)).first->second;
}

void ColorThinwire::deleteSurface() {
    const std::uint32_t number = reader_.variable();
    if (number == kScreen) throw ProtocolError("The server removed the screen.");
    const auto found = surfaces_.find(number);
    if (found == surfaces_.end()) return;
    if (surface_ == &found->second) selectSurface(kScreen);
    surfaces_.erase(found);
}

void ColorThinwire::selectSurface(std::uint32_t number) {
    const auto found = surfaces_.find(number);
    if (found == surfaces_.end()) throw ProtocolError("The server used an unknown surface.");
    surface_ = &found->second;
}

void ColorThinwire::checkHiddenPixels(Size size) const {
    constexpr int kObjectCost = 1024;  // A surface also uses memory when it is small.
    std::uint64_t total = size.area();
    for (const auto& [number, surface] : surfaces_) {
        if (number != kScreen) total += surface.canvas.size().area() + kObjectCost;
    }
    for (const auto& [number, area] : saved_) total += area.pixels.size().area();
    if (total > kMaxHiddenPixels) throw LimitError("The server uses too many hidden pictures.");
}

// --- Numbers ---

void ColorThinwire::answerStopwatch() {
    const std::uint16_t number = reader_.u16();
    const auto start = stopwatches_.find(number);
    if (start == stopwatches_.end()) return;
    const auto time = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start->second);
    stopwatches_.erase(start);
    Bytes answer{kStopwatchAnswer};
    putNumber(answer, number, 2);
    putNumber(answer, static_cast<std::uint32_t>(time.count()), 4);
    listener_.onAnswer(answer);
}

Pixel ColorThinwire::readColor() {
    return trueColor_ ? fromRedFirst(reader_.u24()) : expandColor(reader_.u16());
}

Point ColorThinwire::readPosition() {
    Point& position = surface_->position;
    const Point distance = reader_.distance();
    position = WireReader::checked({position.x + distance.x, position.y + distance.y});
    return position;
}

Rect ColorThinwire::readArea() {
    const Point corner = readPosition();
    const Size size = reader_.size();
    return {corner.x, corner.y, size.width, size.height};
}

Rect ColorThinwire::readPart() {
    const Point corner = reader_.position();
    const Size size = reader_.size();
    return {corner.x, corner.y, size.width, size.height};
}

}  // namespace solidvnc::ica
