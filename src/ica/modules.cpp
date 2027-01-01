// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// docs/ica.md describes the records.
#include "modules.h"

#include <algorithm>
#include <initializer_list>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>

#include "layers.h"

namespace solidvnc::ica {
namespace {

/** The lowest and the highest version of a module that the client can use. */
struct Versions {
    std::uint8_t lowest;
    std::uint8_t highest;
};

/** The identifier of the layer that divides the stream into buffers. */
constexpr std::uint8_t kFrameLayer = 0x09;

/** The first part of each record. */
constexpr std::size_t kHeaderSize = 36;

/** The number of modes of the text screen. */
constexpr std::size_t kTextModes = 8;

/** The virtual channel for the picture. */
constexpr int kPictureChannel = 9;

/**
 * Add a text field. The bytes after the text are 0.
 * @param out     The record.
 * @param text    The text.
 * @param length  The size of the field. The last byte is always 0.
 */
void putText(Bytes& out, std::string_view text, std::size_t length) {
    const std::string_view part = text.substr(0, length - 1);
    out.insert(out.end(), part.begin(), part.end());
    out.insert(out.end(), length - part.size(), std::uint8_t{0});
}

/**
 * Add bytes to a record.
 * @param out   The record.
 * @param data  The bytes.
 */
void append(Bytes& out, const Bytes& data) { out.insert(out.end(), data.begin(), data.end()); }

/**
 * Make a record. The caller adds the values of the module.
 * @param type      The class.
 * @param versions  The versions.
 * @param host      The name of the related module on the server, or an empty text.
 */
Bytes makeRecord(ModuleClass type, Versions versions, std::string_view host) {
    // describeModules() writes the size and the index, which are the first three bytes.
    Bytes record{0, 0, 0, static_cast<std::uint8_t>(type), versions.lowest, versions.highest};
    putText(record, "SOLIDVNC", 13);  // The file name on the client.
    putText(record, host, 9);
    // The date and the size of the file. A server can use them to update an old client.
    record.resize(kHeaderSize);
    return record;
}

/** Make the record of the client program. */
Bytes describeEngine(const ClientDescription& client) {
    constexpr std::uint8_t kKey = 0;
    constexpr std::size_t kTextPosition = 0x58;
    constexpr std::size_t kMaxName = 20;
    Bytes record = makeRecord(ModuleClass::Engine, {1, 4}, "");
    putNumber(record, 4, 4);
    putNumber(record, 0, 4);
    record.push_back(1);
    record.push_back(kKey);
    record.resize(0x34);
    putNumber(record, kTextPosition, 2);
    record.resize(0x42);

    // The texts are an empty folder name, then the name of the computer.
    std::string texts(1, '\0');
    const std::size_t name = kTextPosition + texts.size();
    texts += client.name.substr(0, kMaxName);
    texts += '\0';
    putNumber(record, static_cast<std::uint32_t>(kTextPosition + texts.size() + 7), 2);
    putNumber(record, static_cast<std::uint32_t>(name), 2);
    putNumber(record, kTextPosition, 2);
    putNumber(record, static_cast<std::uint32_t>(texts.size()), 4);
    record.resize(kTextPosition);
    // Each byte mixes with the one before it. The method hides nothing, but the server needs it.
    std::uint8_t last = 0;
    for (std::size_t i = 0; i < texts.size(); ++i) {
        last = static_cast<std::uint8_t>(static_cast<std::uint8_t>(texts[i]) ^
                                         (i == 0 ? kKey | 0x43 : kKey ^ last));
        record.push_back(last);
    }
    return record;
}

/** Make the record of the TCP connection. */
Bytes describeTransport() {
    Bytes record = makeRecord(ModuleClass::Transport, {1, 2}, "");
    putNumber(record, 0x0212, 4);
    // The address of the client. This client does not tell it.
    record.resize(record.size() + 20);
    return record;
}

/**
 * Make the record of a layer.
 * @param host        The name of the module on the server.
 * @param identifier  The number of the layer.
 * @param values      The values of the layer.
 */
Bytes describeLayer(std::string_view host, std::uint32_t identifier, const Bytes& values) {
    Bytes record = makeRecord(ModuleClass::Protocol, {1, 1}, host);
    putNumber(record, identifier, 4);
    append(record, values);
    return record;
}

/** Make the list of the modes of the text screen. */
Bytes describeTextModes() {
    struct TextMode {
        std::uint16_t columns, rows, width, height;
        std::uint8_t letterWidth, letterHeight;
    };
    constexpr TextMode kModes[] = {
        {40, 25, 640, 200, 8, 16},  {80, 25, 640, 200, 8, 8},    {80, 43, 640, 344, 8, 8},
        {80, 50, 640, 400, 8, 8},   {80, 60, 720, 480, 9, 8},    {132, 25, 1188, 400, 9, 16},
        {132, 43, 1188, 350, 9, 8}, {132, 50, 1188, 400, 9, 8},
    };
    static_assert(std::size(kModes) == kTextModes);
    Bytes list;
    std::uint32_t number = 0;
    for (const TextMode& mode : kModes) {
        putNumber(list, number++, 2);
        for (const std::uint16_t value : {mode.columns, mode.rows, mode.width, mode.height}) {
            putNumber(list, value, 2);
        }
        list.push_back(mode.letterWidth);
        list.push_back(mode.letterHeight);
    }
    return list;
}

/** Make the record of the ICA 3.0 commands for WinFrame. */
Bytes describeClassicCommands() {
    Bytes record = makeRecord(ModuleClass::WinStation, {1, 3}, "WDICA");
    record.resize(0x30);
    putNumber(record, 3, 4);
    putNumber(record, kTextModes, 2);
    putNumber(record, 72, 2);  // The position of the modes in the record.
    // The function of these values is not known.
    for (const std::uint32_t value : {0x00060800U, 0xFFFF0006U, 0x0001FFFFU, 0U}) {
        putNumber(record, value, 4);
    }
    append(record, describeTextModes());
    return record;
}

/** A list of the functions that a server can use because the client has them. */
class FunctionList {
public:
    /**
     * Add a function.
     * @param identifier  The number of the function.
     * @param values      The values of the function.
     */
    void add(std::uint32_t identifier, std::initializer_list<std::uint8_t> values) {
        ++count_;
        putNumber(entries_, static_cast<std::uint32_t>(values.size() + 4), 2);
        putNumber(entries_, identifier, 2);
        entries_.insert(entries_.end(), values.begin(), values.end());
    }

    /** Get the bytes of the list. */
    Bytes bytes() const {
        constexpr std::uint32_t kFirst = 4;  // The position of the first function.
        Bytes list;
        putNumber(list, count_ << 8, 2);
        putNumber(list, kFirst, 2);
        append(list, entries_);
        return list;
    }

private:
    std::uint32_t count_ = 0;
    Bytes entries_;
};

/** Make the record of the ICA 3.0 commands for MetaFrame XP and all later servers. */
Bytes describeModernCommands() {
    constexpr std::uint32_t kMaxBuffer = 5000;
    constexpr std::uint32_t kReserve = 44;  // The bytes that the headers of a buffer can use.
    constexpr std::uint32_t kLists = 0x56;  // The position of the first list.
    const Bytes modes = describeTextModes();
    Bytes channels;
    putText(channels, "CTXTW  ", 8);
    putNumber(channels, kPictureChannel, 2);
    // The client sends the credentials when the server asks for them.
    FunctionList functions;
    functions.add(0x12, {1, 0});
    const Bytes functionBytes = functions.bytes();

    Bytes record = makeRecord(ModuleClass::WinStation, {1, 9}, "WDICA");
    record.resize(0x30);
    putNumber(record, 7, 4);
    putNumber(record, kTextModes, 2);
    putNumber(record, kLists, 2);
    putNumber(record, kMaxBuffer, 2);
    putNumber(record, kReserve, 2);
    putNumber(record, kReserve, 2);
    record.resize(0x48);
    std::size_t position = kLists + modes.size();
    putNumber(record, 1, 2);  // The number of channels.
    putNumber(record, static_cast<std::uint32_t>(position), 2);
    record.resize(0x52);
    position += channels.size();
    putNumber(record, static_cast<std::uint32_t>(functionBytes.size()), 2);
    putNumber(record, static_cast<std::uint32_t>(position), 2);
    append(record, modes);
    append(record, channels);
    append(record, functionBytes);
    return record;
}

/** The bits for the numbers of colors of a screen. */
enum ColorBit : std::uint32_t {
    kColors16 = 1,
    kColors256 = 2,
    kColors15Bits = 4,
    kColors24Bits = 8,
};

/** Adds the screen modes and the cache to a record of the picture channel. */
class PictureRecord {
public:
    /**
     * Start the record.
     * @param versions  The versions of the picture format.
     * @param cache     The memory for pictures, in bytes.
     */
    PictureRecord(Versions versions, std::size_t cache)
        : record_(makeRecord(ModuleClass::VirtualChannel, versions, "vdtw30")),
          cache_(static_cast<std::uint32_t>(cache)) {
        putNumber(record_, 1U << kPictureChannel, 4);
        record_.resize(record_.size() + 8);
    }

    /**
     * Add a screen mode.
     * @param flags   The properties of the client.
     * @param colors  A set of ColorBit values.
     * @param size    The size of the screen.
     */
    void addMode(std::uint32_t flags, std::uint32_t colors, Size size) {
        putNumber(record_, 0x80000000, 4);
        putNumber(record_, cache_, 4);
        putNumber(record_, flags, 4);
        putNumber(record_, colors, 4);
        putNumber(record_, 20, 2);  // The position of the size in this mode.
        putNumber(record_, 1, 2);
        putNumber(record_, static_cast<std::uint32_t>(size.width), 2);
        putNumber(record_, static_cast<std::uint32_t>(size.height), 2);
    }

    /**
     * Add the sizes of the cache.
     * @param position  The position in the record.
     * @param end       The size of the record after this function.
     */
    void addCache(std::size_t position, std::size_t end) {
        record_.resize(position);
        putNumber(record_, 0x8000, 4);
        putNumber(record_, cache_, 4);
        record_.resize(end);
    }

    /** Get the record, to read it or to add more values. */
    Bytes& bytes() { return record_; }

private:
    Bytes record_;
    std::uint32_t cache_;
};

/**
 * Make the record of the picture channel for WinFrame.
 * @param client  The size, the colors and the cache of the client.
 */
Bytes describeClassicPicture(const ClientDescription& client) {
    constexpr std::uint32_t kFlags = 0x0101;
    constexpr Size kUsual{1024, 768};
    // WinFrame 1.6 stops with a larger screen, and then refuses the subsequent connections.
    constexpr Size kLimit{1920, 1024};
    const Size screen{std::min(client.screen.width, kLimit.width), std::min(client.screen.height, kLimit.height)};
    PictureRecord record({1, 2}, client.cache);
    // The screen of the session, then the largest screen that the client can have.
    record.addMode(kFlags, client.colors == 16 ? kColors16 : kColors256, screen);
    record.addMode(kFlags, kColors16 | kColors256,
                   {std::max(screen.width, kUsual.width), std::max(screen.height, kUsual.height)});
    record.addCache(0x82, 0x94);
    return std::move(record.bytes());
}

/**
 * Make the record of the picture channel for MetaFrame XP and all later servers.
 * @param client  The size, the colors and the cache of the client.
 */
Bytes describeModernPicture(const ClientDescription& client) {
    constexpr std::uint32_t kMemoryBits = 22;
    constexpr std::uint32_t kCountBits = 15;
    constexpr std::uint32_t kLargestObject = 1U << 18;
    PictureRecord record({1, 5}, client.cache);
    record.addMode(0x0901, client.colors == 1 << 24 ? kColors24Bits : kColors15Bits, client.screen);
    record.addMode(0x0101, kColors16 | kColors256 | kColors15Bits | kColors24Bits, {0xFFFF, 0xFFFF});
    record.addCache(0x84, 0xA4);
    // The memory for the objects of the full-color format.
    putNumber(record.bytes(), kMemoryBits, 2);
    putNumber(record.bytes(), kCountBits, 2);
    putNumber(record.bytes(), kLargestObject, 4);
    record.bytes().resize(0xB0);
    // The Linux agent stops if there is no list. This client has none of the functions.
    const Bytes functions = FunctionList().bytes();
    putNumber(record.bytes(), static_cast<std::uint32_t>(functions.size()), 2);
    putNumber(record.bytes(), 0xB4, 2);
    append(record.bytes(), functions);
    return std::move(record.bytes());
}

}  // namespace

std::vector<Bytes> describeModules(const ClientDescription& client, Generation generation) {
    const bool classic = generation == Generation::Classic;
    std::vector<Bytes> modules{
        describeEngine(client),
        describeTransport(),
        describeLayer("PDRFRAME", kFrameLayer, {}),
        describeLayer("PDCRYPT1", kBasicEncryption, {1}),
        describeLayer("PDCOMP", kCompression, {0, 0, 0, 0}),
        classic ? describeClassicCommands() : describeModernCommands(),
        classic ? describeClassicPicture(client) : describeModernPicture(client),
    };
    std::size_t index = modules.size();
    for (Bytes& record : modules) {
        record[0] = static_cast<std::uint8_t>(record.size());
        record[1] = static_cast<std::uint8_t>(record.size() >> 8);
        record[kModuleIndex] = static_cast<std::uint8_t>(--index);
    }
    return modules;
}

}  // namespace solidvnc::ica
