// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// docs/ica.md describes the records.
#include "modules.h"

#include <algorithm>
#include <string_view>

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
    constexpr std::size_t kTextPosition = 0x4C;
    constexpr std::size_t kMaxName = 20;
    Bytes record = makeRecord(ModuleClass::Engine, {1, 3}, "");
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
    record.insert(record.end(), values.begin(), values.end());
    return record;
}

/** Make the record of the ICA 3.0 commands, with the modes of the text screen. */
Bytes describeCommands() {
    struct TextMode {
        std::uint16_t columns, rows, width, height;
        std::uint8_t letterWidth, letterHeight;
    };
    constexpr TextMode kModes[] = {
        {40, 25, 640, 200, 8, 16},  {80, 25, 640, 200, 8, 8},    {80, 43, 640, 344, 8, 8},
        {80, 50, 640, 400, 8, 8},   {80, 60, 720, 480, 9, 8},    {132, 25, 1188, 400, 9, 16},
        {132, 43, 1188, 350, 9, 8}, {132, 50, 1188, 400, 9, 8},
    };
    Bytes record = makeRecord(ModuleClass::WinStation, {1, 3}, "WDICA");
    record.resize(record.size() + 12);
    putNumber(record, 3, 4);
    putNumber(record, std::size(kModes), 2);
    putNumber(record, 72, 2);  // The position of the modes in the record.
    // The function of these values is not known.
    for (const std::uint32_t value : {0x00060800U, 0xFFFF0006U, 0x0001FFFFU, 0U}) {
        putNumber(record, value, 4);
    }
    std::uint32_t number = 0;
    for (const TextMode& mode : kModes) {
        putNumber(record, number++, 2);
        for (const std::uint16_t value : {mode.columns, mode.rows, mode.width, mode.height}) {
            putNumber(record, value, 2);
        }
        record.push_back(mode.letterWidth);
        record.push_back(mode.letterHeight);
    }
    return record;
}

/**
 * Make the record of the picture channel.
 * @param client  The size, the colors and the cache of the client.
 */
Bytes describePicture(const ClientDescription& client) {
    constexpr int kPictureChannel = 9;
    constexpr std::uint32_t kSixteenColors = 1;
    constexpr std::uint32_t kDeepColors = 2;
    constexpr Size kLargest{1024, 768};
    Bytes record = makeRecord(ModuleClass::VirtualChannel, {1, 2}, "vdtw30");
    putNumber(record, 1U << kPictureChannel, 4);
    record.resize(record.size() + 8);
    /** Add one screen mode. */
    const auto addMode = [&](std::uint32_t colors, Size size) {
        putNumber(record, 0x80000000, 4);
        putNumber(record, static_cast<std::uint32_t>(client.cache), 4);
        putNumber(record, 0x0101, 4);
        putNumber(record, colors, 4);
        putNumber(record, 20, 2);  // The position of the size in this mode.
        putNumber(record, 1, 2);
        putNumber(record, static_cast<std::uint32_t>(size.width), 2);
        putNumber(record, static_cast<std::uint32_t>(size.height), 2);
    };
    // The screen of the session, then the largest screen that the client can have.
    addMode(client.colors == 16 ? kSixteenColors : kDeepColors, client.screen);
    addMode(kSixteenColors | kDeepColors, {std::max(client.screen.width, kLargest.width),
                                           std::max(client.screen.height, kLargest.height)});
    record.resize(record.size() + 34);
    putNumber(record, 0x8000, 4);
    putNumber(record, static_cast<std::uint32_t>(client.cache), 4);
    record.resize(record.size() + 10);
    return record;
}

}  // namespace

std::vector<Bytes> describeModules(const ClientDescription& client) {
    std::vector<Bytes> modules{
        describeEngine(client),
        describeTransport(),
        describeLayer("PDRFRAME", kFrameLayer, {}),
        describeLayer("PDCRYPT1", kBasicEncryption, {1}),
        describeLayer("PDCOMP", kCompression, {0, 0, 0, 0}),
        describeCommands(),
        describePicture(client),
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
