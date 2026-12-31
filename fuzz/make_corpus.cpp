// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Writes one file with server data for each encoding and each handshake.
#include <cstdio>
#include <fstream>
#include <string>

#include "fake_server.h"
#include "screens.h"
#include "solidvnc/rfb/encodings.h"

using namespace solidvnc;
using namespace solidvnc::test;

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
    const std::string directory = std::string(values[1]) + "/";
    const auto save = [&](const std::string& name, const ServerScript& server) {
        std::ofstream file(directory + name, std::ios::binary);
        file.write(reinterpret_cast<const char*>(server.data().data()),
                   static_cast<std::streamsize>(server.data().size()));
    };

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
            save("encoding-" + std::to_string(number) + "-" +
                     std::to_string(static_cast<int>(filter)), server);
        }
    }

    ServerScript other;
    other.handshake(kSize).update(0xFFFF);
    other.rectangle({1, 1, 8, 8}, rfb::encoding::kCopyRect).u16(2).u16(2);
    other.rectangle({1, 0, 9, 1}, rfb::encoding::kCursor).pad(36 + 2);
    other.rectangle({0, 0, 0, 0}, rfb::encoding::kDesktopName).u32(2).text("ab");
    other.rectangle({0, 0, 30, 30}, rfb::encoding::kDesktopSize);
    other.rectangle({0, 0, 40, 30}, rfb::encoding::kExtendedDesktopSize).u8(1).pad(3 + 16);
    other.rectangle({0, 0, 0, 0}, rfb::encoding::kLastRect);
    other.u8(1).pad(3).u16(1).pad(6).u8(2).u8(3).pad(3).u32(4).text("text");
    save("messages", other);

    ServerScript password;
    password.text("RFB 003.008\n").u8(1).u8(2).pad(16).u32(0);
    password.init(kSize);
    save("password", password);
    // fuzz/seeds has the same subtypes with the TLS messages of a real server.
    ServerScript encrypted;
    encrypted.text("RFB 003.008\n").u8(1).u8(19).u8(0).u8(2).u8(0).u8(2).u32(257).u32(262).u8(1);
    save("vencrypt", encrypted);
    ServerScript old;
    old.text("RFB 003.003\n").u32(1);
    old.init(kSize);
    save("version-3.3", old);
    return 0;
}
