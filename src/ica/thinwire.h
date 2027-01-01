// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <memory>
#include <vector>

#include "bitmap.h"
#include "canvas.h"
#include "object_cache.h"
#include "solidvnc/base/framebuffer.h"
#include "solidvnc/base/session.h"
#include "wire_reader.h"

namespace solidvnc::ica {

/** The memory for pictures that the client offers to the server, in bytes. */
constexpr std::size_t kCacheSize = 3 * 1024 * 1024;

/** Receives the events of a Thinwire decoder. */
class ThinwireListener {
public:
    virtual ~ThinwireListener() = default;

    /**
     * The server selected the size of the screen.
     * @param size  The size.
     */
    virtual void onScreen(Size size) = 0;

    /**
     * The mouse pointer has a new shape.
     * @param pointer  The shape.
     */
    virtual void onPointer(const CursorImage& pointer) = 0;
};

/** Reads the patterns that fill areas, and remembers them for the server. */
class BrushReader {
public:
    /**
     * Read a brush.
     * @param reader   The source.
     * @param colors   The number of colors of the screen.
     * @param cache    The cache for the color patterns.
     * @param letters  The cache for the small patterns.
     * @return The brush. It is correct until the next call.
     */
    const Brush& read(WireReader& reader, int colors, ObjectCache& cache, ObjectCache& letters);

private:
    /**
     * Read the pattern of a new brush.
     * @param reader   The source.
     * @param colors   The number of colors of the screen.
     * @param cache    The cache for the color patterns.
     * @param letters  The cache for the small patterns.
     * @param keep     False if the brush is for only one command.
     */
    Brush define(WireReader& reader, int colors, ObjectCache& cache, ObjectCache& letters,
                 bool keep);

    Brush current_;
    std::array<Brush, 112> objects_{};
};

/** The data that all of the commands use. */
struct Workspace {
    /**
     * Make an empty workspace.
     * @param channel   The data of the picture channel.
     * @param receiver  Receives the events.
     */
    Workspace(InputStream& channel, ThinwireListener& receiver)
        : reader(channel), listener(receiver) {}

    /** Tell if the screen has 256 colors. The other screens have 16 colors. */
    bool deep() const { return colors == 256; }

    /** Get the map from the 16 standard colors to the colors of the screen. */
    const ColorMap& standardMap() const;

    /**
     * Read an operation, and a brush if the operation uses a pattern.
     * @param brush  Receives the brush, or null.
     */
    RasterOp readOperation(const Brush*& brush);

    /** Read the brush that an operation uses. */
    const Brush* readBrush() { return &brushes.read(reader, colors, cache, letters); }

    WireReader reader;
    ThinwireListener& listener;
    Canvas canvas;
    int colors = 256;
    std::array<Pixel, 256> palette{};  ///< The color of each color number.
    ObjectCache cache{kCacheSize, BlockSize::Bytes128};
    ObjectCache letters{4096 * 32, BlockSize::Bytes32};  ///< Small letters and patterns.
    BrushReader brushes;
};

/** A group of related commands of the server. It keeps the data that only they use. */
class CommandGroup {
public:
    virtual ~CommandGroup() = default;

    /**
     * Do a command if it is in this group.
     * @param number  The command number.
     * @param work    The shared data.
     * @return False if the command is not in this group.
     */
    virtual bool run(int number, Workspace& work) = 0;
};

/** Make the commands that fill areas. */
std::unique_ptr<CommandGroup> makeFillCommands();

/** Make the commands that copy areas of the screen, and keep areas for later. */
std::unique_ptr<CommandGroup> makeCopyCommands();

/** Make the commands that draw pictures. */
std::unique_ptr<CommandGroup> makeBitmapCommands();

/** Make the commands that draw text. */
std::unique_ptr<CommandGroup> makeTextCommands();

/** Make the commands that draw lines. */
std::unique_ptr<CommandGroup> makeLineCommands();

/** Make the commands for the screen size, the colors and the mouse pointer. */
std::unique_ptr<CommandGroup> makeScreenCommands();

/** Decodes the picture channel of a Citrix server (Thinwire, version 3). */
class Thinwire {
public:
    /**
     * Make a decoder.
     * @param channel   The data of the picture channel.
     * @param listener  Receives the events.
     */
    Thinwire(InputStream& channel, ThinwireListener& listener);

    /** Read one command and do it. */
    void step();

    /** Tell if the picture changed after the last call of render(). */
    bool damaged() const noexcept { return work_.canvas.damaged(); }

    /**
     * Draw the changes in the picture of the session.
     * @param picture  The picture. It must have the size of the screen.
     * @return The areas that changed.
     */
    std::vector<Rect> render(Framebuffer& picture);

private:
    Workspace work_;
    std::vector<std::unique_ptr<CommandGroup>> groups_;
};

}  // namespace solidvnc::ica
