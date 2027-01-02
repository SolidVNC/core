// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Writes the first inputs of the fuzz tests. Each test has a directory with its
// name. fuzz_session gets the data of VNC servers, one file for each encoding
// and each handshake. fuzz_server gets the data of VNC clients, fuzz_peer gets
// the messages between two SolidVNC computers, fuzz_print gets print jobs,
// fuzz_p2p gets the packets of direct connections, fuzz_ica gets the data of
// Citrix servers, fuzz_rdp that of RDP servers, and fuzz_record gets recordings.
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <thread>

#include "color_script.h"
#include "der.h"
#include "fake_codec.h"
#include "fake_server.h"
#include "ica_server.h"
#include "memory_file.h"
#include "path_finder.h"
#include "clear_codec.h"
#include "graphics_server.h"
#include "rdp_server.h"
#include "remote_fx.h"
#include "screens.h"
#include "solidvnc/print/page_images.h"
#include "solidvnc/record/recorder.h"
#include "solidvnc/rfb/encodings.h"
#include "transport.h"
#include "zstd_codec.h"

using namespace solidvnc;
using namespace solidvnc::test;

namespace {

/**
 * Write one input.
 * @param path  The path of the file.
 * @param data  The data.
 */
void save(const std::filesystem::path& path, std::span<const std::uint8_t> data) {
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(data.data()),
               static_cast<std::streamsize>(data.size()));
}

/**
 * Write the data of servers.
 * @param directory  The directory for the files.
 */
void saveServers(const std::filesystem::path& directory) {
    constexpr Size kSize{70, 20};
    const Framebuffer pictures[] = {blockScreen(kSize, 2, 1), blockScreen(kSize, 12, 2),
                                    blockScreen(kSize, 60, 3), gradientScreen(kSize)};
    for (const std::int32_t number : encoderNumbers()) {
        for (const TightFilter filter :
             {TightFilter::Automatic, TightFilter::Copy, TightFilter::Gradient}) {
            if (number != rfb::encoding::kTight && filter != TightFilter::Automatic) continue;
            const auto encoder = makeEncoder(number, filter);
            ServerScript server;
            server.handshake(kSize);
            for (const Framebuffer& picture : pictures) {
                server.update(1).pixels(*encoder, picture, {0, 0, kSize.width, kSize.height});
            }
            save(directory / ("encoding-" + std::to_string(number) + "-" +
                              std::to_string(static_cast<int>(filter))), server.data());
        }
    }

    ServerScript video;
    video.handshake(kSize);
    const auto encoder = FakeCodec().makeEncoder({kSize, 30, 1});
    for (const Framebuffer& picture : pictures) {
        std::vector<std::uint8_t> frame;
        const bool first = &picture == pictures;
        encoder->encode(picture.row(0), kSize.width, first, frame);
        video.update(1).rectangle({0, 0, kSize.width, kSize.height}, rfb::encoding::kH264);
        video.u32(static_cast<std::uint32_t>(frame.size())).u32(first ? 2 : 0).bytes(frame);
    }
    save(directory / "encoding-50", video.data());

    ServerScript other;
    other.handshake(kSize).update(0xFFFF);
    other.rectangle({1, 1, 8, 8}, rfb::encoding::kCopyRect).u16(2).u16(2);
    other.rectangle({1, 0, 9, 1}, rfb::encoding::kCursor).pad(36 + 2);
    other.rectangle({0, 0, 0, 0}, rfb::encoding::kDesktopName).u32(2).text("ab");
    other.rectangle({0, 0, 30, 30}, rfb::encoding::kDesktopSize);
    other.rectangle({0, 0, 40, 30}, rfb::encoding::kExtendedDesktopSize).u8(1).pad(3 + 16);
    other.rectangle({0, 0, 0, 0}, rfb::encoding::kLastRect);
    other.u8(1).pad(3).u16(1).pad(6).u8(2).u8(3).pad(3).u32(4).text("text");
    save(directory / "messages", other.data());

    ServerScript password;
    password.text("RFB 003.008\n").u8(1).u8(2).pad(16).u32(0);
    password.init(kSize);
    save(directory / "password", password.data());
    // fuzz/seeds has the same subtypes with the TLS messages of a real server.
    ServerScript encrypted;
    encrypted.text("RFB 003.008\n").u8(1).u8(19).u8(0).u8(2).u8(0).u8(2).u32(257).u32(262).u8(1);
    save(directory / "vencrypt", encrypted.data());
    ServerScript old;
    old.text("RFB 003.003\n").u32(1);
    old.init(kSize);
    save(directory / "version-3.3", old.data());
}

/**
 * Write the data of clients.
 * @param directory  The directory for the files.
 */
void saveClients(const std::filesystem::path& directory) {
    /** One pixel format, as in the SetPixelFormat message. */
    struct Format {
        std::uint8_t bits, depth, bigEndian, trueColor;
        std::uint16_t red, green, blue;
        std::uint8_t redShift, greenShift, blueShift;
    };
    constexpr Format kFormats[] = {{32, 24, 0, 1, 255, 255, 255, 16, 8, 0},
                                   {32, 24, 1, 1, 255, 255, 255, 0, 8, 16},
                                   {16, 16, 0, 1, 31, 63, 31, 11, 5, 0},
                                   {8, 8, 0, 1, 7, 7, 3, 0, 3, 6},
                                   {8, 8, 0, 0, 0, 0, 0, 0, 0, 0}};
    for (const std::int32_t encoding : {rfb::encoding::kRaw, rfb::encoding::kHextile,
                                        rfb::encoding::kZrle, rfb::encoding::kTight,
                                        rfb::encoding::kZstd}) {
        for (const Format& f : kFormats) {
            ByteWriter client;
            client.text("RFB 003.008\n").u8(1).u8(1);
            client.u8(0).pad(3).u8(f.bits).u8(f.depth).u8(f.bigEndian).u8(f.trueColor);
            client.u16(f.red).u16(f.green).u16(f.blue);
            client.u8(f.redShift).u8(f.greenShift).u8(f.blueShift).pad(3);
            client.u8(2).pad(1).u16(6).u32(static_cast<std::uint32_t>(encoding));
            for (const std::int32_t number :
                 {rfb::encoding::kCursor, rfb::encoding::kDesktopName,
                  rfb::encoding::kExtendedDesktopSize, rfb::encoding::kFirstCompressLevel + 6,
                  rfb::encoding::kFirstZstdWindow + rfb::kDefaultWindowLog}) {
                client.u32(static_cast<std::uint32_t>(number));
            }
            client.u8(3).u8(0).u16(0).u16(0).u16(100).u16(60);      // Ask for the picture.
            client.u8(4).u8(1).pad(2).u32('a');                     // Push a key.
            client.u8(5).u8(1).u16(20).u16(30);                     // Push a mouse button.
            client.u8(6).pad(3).u32(4).text("text");                // Send the clipboard.
            client.u8(251).pad(1).u16(80).u16(50).u8(1).pad(1);     // Ask for a new size.
            client.u32(1).u16(0).u16(0).u16(80).u16(50).u32(0);
            client.u8(3).u8(1).u16(0).u16(0).u16(80).u16(50);
            save(directory / ("format-" + std::to_string(encoding) + "-" +
                              std::to_string(&f - kFormats)), client.data());
        }
    }
    ByteWriter password;
    password.text("RFB 003.007\n").u8(2).pad(16).u8(0);
    save(directory / "password", password.data());
    ByteWriter encrypted;
    encrypted.text("RFB 003.008\n").u8(19).u8(0).u8(2).u32(262).u8(22).u8(3).u8(1).u16(4).u8(1);
    save(directory / "vencrypt", encrypted.data());
    ByteWriter old;
    old.text("RFB 003.003\n").pad(16).u8(0);
    save(directory / "version-3.3", old.data());
}

/**
 * Write the messages of the channel between two SolidVNC computers.
 * @param directory  The directory for the files.
 */
void savePeers(const std::filesystem::path& directory) {
    for (const std::uint8_t side : {0, 1}) {
        ByteWriter data;
        data.u8(side);
        data.u8(0).u16(5).u8(1).u32(0xFFFFFFFF);
        data.u8(1).u16(9).u8(1).u8(3).text("Kimtext");
        data.u8(0).u16(2).u8(2).u8(1);
        save(directory / ("chat-" + std::to_string(side)), data.data());

        // A file from the other side, and then the answers for a file to the other side.
        const auto put = [&data](const ByteWriter& message) {
            data.u8(2).u16(static_cast<std::uint16_t>(message.size())).bytes(message.data());
        };
        const std::uint32_t theirs = side == 0 ? 1 : 2;
        const std::uint32_t ours = 3 - theirs;
        put(ByteWriter().u8(1).u32(theirs).u32(0).u32(50).u32(0).u32(1).text("a/b.txt"));
        put(ByteWriter().u8(3).u32(theirs).pad(20));
        put(ByteWriter().u8(3).u32(theirs).pad(30));
        put(ByteWriter().u8(5).u32(theirs));
        put(ByteWriter().u8(2).u32(ours).u32(0).u32(10).u32(60000));
        put(ByteWriter().u8(4).u32(ours).u32(0).u32(50000));
        put(ByteWriter().u8(7).u32(ours));
        put(ByteWriter().u8(6).u32(theirs).u8(1));
        put(ByteWriter().u8(8).u32(4).u32(0).u32(50).u32(0).u32(1).u8(1).u8(2).u8(1).u16(3).text("title"));
        data.u8(4).u16(14).u8(1).u8(15).u16(300).u16(2100).u16(2970).text("printer");
        data.u8(3).u16(7).u8(1).u8(0).u8(2).u32(44100);
        data.u8(3).u16(9).u8(2).pad(8);

        // Opus packets of each type: for speech, for the two and for music.
        data.u8(3).u16(7).u8(1).u8(1).u8(2).u32(48000);
        for (const std::uint8_t type : {0x0C, 0x6C, 0xFC}) {
            data.u8(3).u16(62).u8(2).u8(type);
            for (int i = 0; i < 60; ++i) data.u8(static_cast<std::uint8_t>(i * 37 + type));
        }
        save(directory / ("file-" + std::to_string(side)), data.data());
    }
}

/**
 * Write the sign-in messages of SolidVNC servers and clients.
 * @param directory  The directory for the files.
 */
void saveSignIns(const std::filesystem::path& directory) {
    // The first byte selects the side that reads: 0 is the server.
    ByteWriter password;
    password.u8(0).u8(1).u16(3).text("sam").u16(6).text("secret");
    password.u16(6).text("123456").u16(2).text("pc");
    save(directory / "password", password.data());
    ByteWriter token;
    token.u8(0).u8(2).u16(5).pad(5).u16(3).pad(3).u16(1).text("1").u16(0);
    save(directory / "token", token.data());
    ByteWriter server;
    server.u8(1).pad(32).u8(3);
    server.u8(3).u16(28).u16(10).text("https://id").u16(2).text("id").u16(8).text("openid x").u16(0);
    server.u8(2).u16(0).u8(1).u16(0);
    server.u8(1).u16(4).text("Text").u8(2).u8(1).u16(4).text("Code").u8(0).u16(0);
    server.u8(2).u16(2).pad(2).u8(0);
    save(directory / "server", server.data());
}

/**
 * Write the keys of an account service and tokens.
 * @param directory  The directory for the files.
 */
void saveOpenIds(const std::filesystem::path& directory) {
    const std::string coordinates(42, 'A');
    ByteWriter data;
    data.text(R"({"keys": [{"kty": "EC", "crv": "P-256", "kid": "1", "x": ")" + coordinates + "A\", \"y\": \"" + coordinates +
              R"(A"}, {"kty": "RSA", "use": "sig", "n": "-_8", "e": "AQAB", "x\u00e9": [1.5e3, true, null]}]})");
    data.u8(0);
    data.text("eyJhbGciOiJFUzI1NiIsImtpZCI6IjEifQ.eyJpc3MiOiJodHRwczovL2lkIn0.").text(std::string(86, 'A'));
    save(directory / "token", data.data());
}

/**
 * Write recordings, with and without the end.
 * @param directory  The directory for the files.
 */
void saveRecordings(const std::filesystem::path& directory) {
    constexpr Size kSize{100, 60};
    constexpr Rect kFull{0, 0, kSize.width, kSize.height};
    Bytes file;
    rfb::ServerScreen screen(kSize, "name");
    record::Recorder recorder(screen, std::make_unique<MemoryFile>(file));
    screen.update(textScreen(kSize), {&kFull, 1});
    screen.setCursor({{2, 1}, {1, 0}, {0xFF102030, 0}});
    recorder.addChat("text", "Kim");
    recorder.addSound({8000, 1}, std::vector<std::int16_t>(800, 9));
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    screen.resize({80, 50});
    recorder.stop();
    save(directory / "complete", file);
    save(directory / "no-end", std::span(file).first(file.size() - 20));
}

/**
 * Write print jobs. The fuzz test compresses them.
 * @param directory  The directory for the files.
 */
void savePages(const std::filesystem::path& directory) {
    for (const bool color : {false, true}) {
        Bytes file;
        MemoryFile out(file);
        print::PageImageWriter writer(out);
        const print::PageFormat format{20, 9, 300, color};
        for (int page = 0; page < 2; ++page) {
            writer.beginPage(format);
            Bytes row(format.rowBytes(), 0xFF);
            for (std::size_t y = 0; y < 9; ++y) {
                if (y > 3) row[y] = static_cast<std::uint8_t>(y * 31);
                writer.writeRows(row);
            }
        }
        writer.finish();
        Bytes raster(100'000);
        std::span<const std::uint8_t> input(file);
        raster.resize(rfb::makeZstdExpander(rfb::kDefaultWindowLog)->expand(input, raster));
        save(directory / (color ? "color" : "gray"), raster);
    }
}

/**
 * Write the data of Citrix servers.
 * @param directory  The directory for the files.
 */
void saveIcaServers(const std::filesystem::path& directory) {
    constexpr Size kSize{100, 60};
    const DrawScript drawings = drawEachCommand(kSize, 256);
    for (const bool encrypt : {false, true}) {
        for (const bool compress : {false, true}) {
            IcaServer server({encrypt, compress});
            server.draw(drawings);
            if (encrypt) server.stopEncryption().draw(drawings);
            save(directory / ("protection-" + std::to_string(encrypt) + std::to_string(compress)),
                 server.data());
        }
    }
    save(directory / "colors-16", IcaServer({}).draw(drawEachCommand(kSize, 16)).data());
    for (const int bits : {15, 24}) {
        IcaServer::Options options;
        options.modern = true;
        IcaServer server(options);
        server.send(ica::Bytes{0x44, 0, 0}).draw(drawEachColorCommand(kSize, bits));
        save(directory / ("color-bits-" + std::to_string(bits)), server.data());
    }
}

/**
 * Write the data of RDP servers. The first byte selects the test.
 * @param directory  The directory for the files.
 */
void saveRdpServers(const std::filesystem::path& directory) {
    /** Write one input. */
    const auto put = [&](const std::string& name, std::uint8_t test,
                         std::span<const std::uint8_t> data) {
        save(directory / name, ByteWriter().u8(test).bytes(data).data());
    };
    constexpr Size kSize{70, 20};
    for (const int bits : kRdpColorBits) {
        RdpServer server(kSize, bits);
        for (const Framebuffer& picture :
             {blockScreen(kSize, 2, 1), blockScreen(kSize, 12, 2), gradientScreen(kSize)}) {
            server.draw(picture);
        }
        put("colors-" + std::to_string(bits), 0, server.data());
    }
    for (const auto& [name, encoding] : kGraphicsEncodings) {
        RdpServer server(kSize, 32);
        GraphicsServer(server, kSize).draw(textScreen(kSize), encoding);
        put(std::string("graphics-") + name, 0, server.data());
    }
    for (const auto method : {ClearMethod::Runs, ClearMethod::Plain, ClearMethod::NsCodec,
                              ClearMethod::Palette}) {
        RdpServer server(kSize, 32);
        ClearEncoder encoder;
        const rdp::Bytes picture = encoder.encode(blockScreen({30, 20}, 4, 1), method, 2);
        GraphicsServer(server, kSize)
            .drawData(1, 8, {0, 0, 30, 20}, picture)
            .drawData(1, 8, {30, 0, 30, 20}, encoder.useGlyph(2))
            .end();
        put("graphics-clear-" + std::to_string(static_cast<int>(method)), 0, server.data());
    }
    /** Write two pictures for one of the decoders. */
    const auto putPictures = [&](const std::string& name, std::uint8_t decoder,
                                 const rdp::Bytes& first, const rdp::Bytes& second) {
        rdp::PduWriter out;
        out.u8(decoder).le16(static_cast<std::uint32_t>(first.size())).add(first).add(second);
        put("pictures-" + name, 6, out.data());
    };
    constexpr Size kPicture{90, 66};
    const Framebuffer text = textScreen(kPicture);
    const Framebuffer photo = photoScreen(kPicture);
    for (const auto method : {ClearMethod::Runs, ClearMethod::Columns, ClearMethod::Plain,
                              ClearMethod::NsCodec, ClearMethod::Palette}) {
        ClearEncoder encoder;
        const rdp::Bytes first = encoder.encode(text, method);
        putPictures("clear-" + std::to_string(static_cast<int>(method)), 0, first,
                    encoder.encode(text, method));
    }
    for (const auto layout : {rdp::BandLayout::Usual, rdp::BandLayout::Extended}) {
        ProgressiveEncoder encoder(layout);
        const rdp::Bytes first = encoder.start(photo, 3);
        putPictures("progressive-" + std::to_string(static_cast<int>(layout)), 1, first,
                    encoder.upgrade(0));
        const rdp::Bytes full = encoder.start(photo);
        putPictures("difference-" + std::to_string(static_cast<int>(layout)), 1, full,
                    encoder.change(text));
    }
    putPictures("remotefx", 2, encodeRemoteFx(photo, rdp::RunLengthMode::One),
                encodeRemoteFx(text, rdp::RunLengthMode::Three));
    putPictures("planar", 3, encodePlanar(photo, 2, true),
                encodeBitmap(text, {0, 0, kPicture.width, kPicture.height}, 32));
    {
        RdpServer server(kSize, 32);
        ProgressiveEncoder encoder(rdp::BandLayout::Extended);
        GraphicsServer graphics(server, kSize);
        graphics.drawProgressive(1, encoder.start(photoScreen(kSize), 4));
        graphics.drawProgressive(1, encoder.upgrade(2)).drawProgressive(1, encoder.upgrade(0)).end();
        graphics.send(GraphicsCommand::DeleteProgressive, {1, 0, 0});
        graphics.send(GraphicsCommand::CreateSurface, {2, 20, 20}, rdp::Bytes{0x20});
        graphics.send(GraphicsCommand::Fill, {2, 0x00FF, 0, 1, 0, 0, 20, 20});
        graphics.send(GraphicsCommand::CopySurface, {2, 1, 0, 0, 20, 20, 1, 10, 10});
        graphics.send(GraphicsCommand::Store, {2, 0, 0, 0, 0, 7, 4, 4, 11, 11});
        graphics.send(GraphicsCommand::Restore, {7, 1, 1, 50, 10});
        graphics.send(GraphicsCommand::RemoveStored, {7}).end();
        put("graphics-surfaces", 0, server.data());
    }
    RdpServer pointers(kSize, 32);
    rdp::PduWriter shape;
    shape.le16(32).le16(3).le16(0).le16(0).le16(1).le16(1).le16(0).le16(4).zeros(4);
    pointers.sendFast(11, shape.data()).sendFast(10, rdp::PduWriter().le16(3).data());
    pointers.sendFast(5, {}).sendFast(6, {}).draw(gradientScreen(kSize), false);
    pointers.send(rdp::PduWriter().le16(6).le16(0x16).le16(kRdpChannel)).activate({30, 30});
    put("pointers", 0, pointers.data());

    // The functions, the start, a list with "Text", and the text "a".
    RdpServer clipboard(kSize, 16);
    clipboard.sendClipboard(7, 0, rdp::Bytes{1, 0, 0, 0, 1, 0, 12, 0, 2, 0, 0, 0, 2, 0, 0, 0});
    clipboard.sendClipboard(1, 0, {}).sendClipboard(2, 0, rdp::Bytes{13, 0, 0, 0, 'T', 0, 0, 0});
    clipboard.sendClipboard(5, 1, rdp::Bytes{'a', 0, 0, 0}).sendClipboard(4, 0, rdp::Bytes{13, 0, 0, 0});
    clipboard.sendVirtual(kRdpClipboard, rdp::Bytes(40, 0), 10);
    put("clipboard", 0, clipboard.data());

    // The functions, the display channel, its functions in two parts, and the end.
    RdpServer display(kSize, 16);
    display.sendVirtual(kRdpDynamic, rdp::Bytes{0x58, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    rdp::PduWriter create;
    create.add({0x10, 7}).text("Microsoft::Windows::RDS::DisplayControl").u8(0);
    display.sendVirtual(kRdpDynamic, create.data());
    display.sendVirtual(kRdpDynamic, rdp::Bytes{0x20, 7, 20, 5, 0, 0, 0, 20, 0, 0, 0});
    display.sendVirtual(kRdpDynamic, rdp::Bytes{0x30, 7, 1, 0, 0, 0, 0, 16, 0, 0, 0, 16, 0, 0});
    display.sendVirtual(kRdpDynamic, rdp::Bytes{0x40, 7});
    put("display", 0, display.data());

    // One format, the volume, and the same block in the two types of messages.
    RdpServer sound(kSize, 16, true);
    rdp::PduWriter formats;
    formats.add({7, 0, 38, 0}).zeros(14).le16(1).zeros(1).le16(8).zeros(1);
    formats.le16(1).le16(2).le32(44100).le32(176400).le16(4).le16(16).le16(0);
    sound.sendVirtual(kRdpSound, formats.data());
    sound.sendVirtual(kRdpSound, rdp::Bytes{3, 0, 4, 0, 0xFF, 0x7F, 0xFF, 0x7F});
    sound.sendVirtual(kRdpSound, rdp::Bytes{2, 0, 16, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 2, 3, 4});
    sound.sendVirtual(kRdpSound, rdp::Bytes{0, 0, 0, 0, 5, 6, 7, 8});
    sound.sendVirtual(kRdpSound, rdp::Bytes{13, 0, 16, 0, 1, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4});
    put("sound", 5, sound.data());

    // The same format and a block of sound on the dynamic channel.
    RdpServer dynamicSound(kSize, 16, true);
    dynamicSound.sendVirtual(
        kRdpDynamic, rdp::PduWriter().add({0x10, 9}).text("AUDIO_PLAYBACK_DVC").u8(0).data());
    dynamicSound.sendVirtual(kRdpDynamic,
                             rdp::PduWriter().add({0x30, 9}).add(formats.data()).data());
    dynamicSound.sendVirtual(
        kRdpDynamic,
        rdp::PduWriter().add({0x30, 9, 13, 0, 16, 0, 1, 0, 0, 0, 2}).zeros(7).le32(4).data());
    put("sound-dynamic", 5, dynamicSound.data());

    rdp::PduWriter challenge;
    challenge.text("NTLMSSP").u8(0);
    challenge.le32(2).le32(0).le32(0).le32(0xE28A8233).zeros(16).le16(4).le16(4).le32(48).zeros(4);
    put("ntlm", 2, challenge.data());
    using rdp::DerTag;
    const rdp::Bytes token{challenge.data().begin(), challenge.data().end()};
    put("nla", 1,
        rdp::derItem(DerTag::Sequence,
                     {rdp::derItem(rdp::contextTag(0), {rdp::derInteger(6)}),
                      rdp::derItem(rdp::contextTag(1),
                                   {rdp::derItem(DerTag::Sequence,
                                                 {rdp::derItem(DerTag::Sequence,
                                                               {rdp::derItem(rdp::contextTag(0),
                                                                             {rdp::derItem(
                                                                                 DerTag::OctetString,
                                                                                 {token})})})})})}));
    const rdp::Bytes host = rdp::toUtf16("pc");
    rdp::PduWriter redirection;
    redirection.le16(0x400).le16(42).le32(7).le32(7);
    redirection.le32(4).add(host).le32(6).text("token\n");
    redirection.le32(4).add(host);
    put("redirection", 7, redirection.data());
    rdp::PduWriter license;
    license.add({1, 3, 0, 0}).zeros(32).le32(1).le32(0).le32(0).le16(13).le16(4).le32(1);
    license.le16(3).le16(0).le32(0);
    put("license", 3, license.data());
    put("security", 4, rdp::Bytes{3, 0, 0, 19, 14, 0xD0, 0, 0, 0, 0, 0, 2, 0, 8, 0, 1, 0, 0, 0});
}

/**
 * Write the packets, the offers and the gateway messages of direct connections. The first byte selects the part of the test.
 * @param directory  The directory for the files.
 */
void savePackets(const std::filesystem::path& directory) {
    using namespace p2p;
    const auto write = [&](const char* name, std::uint8_t part, ByteView data) {
        Bytes input{part};
        input.insert(input.end(), data.begin(), data.end());
        save(directory / name, input);
    };
    Address address;
    address.ip = {1, 2, 3, 4};
    StunMessage message(StunMethod::Allocate, StunClass::Error, StunMessage::randomId());
    message.add(StunAttribute::Realm, "realm").addAddress(StunAttribute::XorMappedAddress, address);
    message.add(StunAttribute::ErrorCode, Bytes{0, 0, 4, 1}).addNumber(StunAttribute::Lifetime, 600);
    const Bytes stun = message.encode(viewOf("key"));
    write("stun", 0, stun);
    write("path", 3, stun);

    Offer offer = Offer::create();
    offer.candidates = {{CandidateKind::Local, address}, {CandidateKind::Relay, address}};
    write("offer", 1, viewOf(offer.toText()));
    write("gateway", 4, viewOf("SERVERS STUN,a,1 TURN,b,2,dXNlcg,cGFzcw NEW,1\nCODE 123456789\nCALL 1 ONCE AQ\n"));

    Bytes frames{6, 0x40, 0, 0, 5, 1, 2, 3, 4, 5, 0, 0, 0};
    frames.insert(frames.end(), stun.begin(), stun.end());
    write("frames", 5, frames);

    // The packets of two sides, without their secrets. The test supplies them.
    Transport first({}, {}), second({}, {});
    Bytes packets, packet;
    const Time start{std::chrono::hours(1)};
    for (int i = 0; i < 20; ++i) {
        const Time now = start + std::chrono::milliseconds(50 * i);
        first.write(Bytes(30, 1));
        second.write(Bytes(40, 2));
        for (Transport* const side : {&first, &second}) {
            while (side->nextPacket(packet, now)) {
                (side == &first ? second : first).receive(packet, now);
                packet.erase(packet.begin() + 1, packet.begin() + 1 + std::tuple_size_v<Token>);
                packets.push_back(static_cast<std::uint8_t>(packet.size()));
                packets.insert(packets.end(), packet.begin(), packet.end());
            }
        }
    }
    write("transport", 2, packets);
}

}  // namespace

/**
 * Start the program.
 * @param count   The number of arguments.
 * @param values  The arguments. The first one is the directory for the files.
 */
int main(int count, char** values) {
    if (count != 2) {
        std::fputs("usage: make_corpus DIRECTORY\n", stderr);
        return 2;
    }
    const std::filesystem::path directory = values[1];
    const auto make = [&](const char* name, void (*write)(const std::filesystem::path&)) {
        std::filesystem::create_directories(directory / name);
        write(directory / name);
    };
    make("fuzz_session", saveServers);
    make("fuzz_server", saveClients);
    make("fuzz_peer", savePeers);
    make("fuzz_sign_in", saveSignIns);
    make("fuzz_open_id", saveOpenIds);
    make("fuzz_p2p", savePackets);
    make("fuzz_print", savePages);
    make("fuzz_ica", saveIcaServers);
    make("fuzz_rdp", saveRdpServers);
    make("fuzz_record", saveRecordings);
    return 0;
}
