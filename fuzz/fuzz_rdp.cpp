// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A fuzz test for all of the data that an RDP server can send to our own RDP
// client. The first byte selects the part of the connection, because the
// encryption and the random values stop a fuzz test of a full connection.
#include "credssp.h"
#include "license.h"
#include "rdp_server.h"
#include "viewer.h"

using namespace solidvnc;

/**
 * Do one test.
 * @param data  The data of the server.
 * @param size  The number of bytes.
 */
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size == 0) return 0;
    const rdp::ByteView input(data + 1, size - 1);
    const rdp::Account account{{}, rdp::toUtf16("user"), rdp::toUtf16("password")};
    try {
        switch (data[0]) {
            case 1: {
                ReplayStream stream({input.begin(), input.end()});
                ByteReader reader(stream);
                rdp::signInWithNla(reader, stream, rdp::Bytes(100, 1), account);
                break;
            }
            case 2: {
                rdp::Ntlm ntlm({});
                ntlm.negotiate();
                ntlm.authenticate(input, account);
                break;
            }
            case 3: {
                rdp::License license("user", "pc", {});
                // Each message has its length in the bytes 2 and 3.
                rdp::PduReader messages(input);
                while (messages.left() >= 4) {
                    const rdp::ByteView rest = messages.rest();
                    const auto length = static_cast<std::size_t>(rest[2] | rest[3] << 8);
                    license.answer(messages.take(std::max<std::size_t>(length, 4)));
                }
                break;
            }
            case 4: {
                ReplayStream* const stream = new ReplayStream({input.begin(), input.end()});
                rdp::Transport transport{std::unique_ptr<Stream>(stream)};
                Viewer viewer;
                transport.secure(viewer, {});
                break;
            }
            default: {
                rdp::ClientOptions options;
                options.maxPixels = 256 * 256;  // A small limit keeps the test fast.
                options.sound = data[0] == 5;
                fuzzClient<test::PlainRdpSession>(input.data(), input.size(), options);
            }
        }
    } catch (const Error&) {
        // The data was not correct, and the client found it.
    }
    return 0;
}
