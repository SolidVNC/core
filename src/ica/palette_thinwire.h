// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <array>
#include <memory>
#include <vector>

#include "bitmap.h"
#include "canvas.h"
#include "object_cache.h"
#include "thinwire.h"

namespace solidvnc::ica {

/** The command that starts a screen of the palette format. */
constexpr int kPaletteScreen = 0x83;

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
     * @param source    The data of the picture channel.
     * @param receiver  Receives the events.
     */
    Workspace(WireReader& source, ThinwireListener& receiver)
        : reader(source), listener(receiver) {}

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

    WireReader& reader;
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

/**
 * The first generation of the picture format. Its screens have 16 or 256
 * colors. WinFrame and MetaFrame use it.
 */
class PaletteThinwire final : public PictureDecoder {
public:
    /**
     * Make a decoder.
     * @param reader    The data of the picture channel.
     * @param listener  Receives the events.
     */
    PaletteThinwire(WireReader& reader, ThinwireListener& listener);

    void run(int number) override;
    bool damaged() const noexcept override { return work_.canvas.damaged(); }
    std::vector<Rect> render(Framebuffer& picture) override;

private:
    Workspace work_;
    std::vector<std::unique_ptr<CommandGroup>> groups_;
};

}  // namespace solidvnc::ica
