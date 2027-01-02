// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A fuzz test for all of the data that an RDP server can send to our own RDP
// client. The first byte selects the part of the connection, because the
// encryption and the random values stop a fuzz test of a full connection.
#include <array>

#include "credssp.h"
#include "graphics/clear_codec.h"
#include "graphics/progressive.h"
#include "graphics/remote_fx.h"
#include "graphics/simple_decoders.h"
#include "license.h"
#include "ntlm.h"
#include "rdp_server.h"
#include "redirection.h"
#include "viewer.h"

using namespace solidvnc;

namespace {

/**
 * Draw two pictures on a surface. The second one can use data of the first one.
 * @param data  The number of the encoding, the size of the first picture, and the pictures.
 */
void drawPictures(rdp::PduReader data) {
    constexpr Rect kArea{3, 5, 90, 66};
    rdp::ClearCodecDecoder clear;
    rdp::ProgressiveDecoder progressive;
    rdp::RemoteFxDecoder remoteFx;
    rdp::PlanarSurfaceDecoder planar;
    const std::array<rdp::SurfaceDecoder*, 4> decoders{&clear, &progressive, &remoteFx, &planar};
    rdp::SurfaceDecoder& decoder = *decoders[data.u8() % decoders.size()];
    Framebuffer surface;
    surface.resize({100, 80});
    std::vector<Rect> damage;
    decoder.draw(data.take(data.u16()), kArea, surface, damage);
    decoder.draw(data.rest(), kArea, surface, damage);
}

}  // namespace

/**
 * Do one test.
 * @param data  The data of the server.
 * @param size  The number of bytes.
 */
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (size == 0) return 0;
    const rdp::ByteView input(data + 1, size - 1);
    const Credentials account{"user", "password"};
    try {
        switch (data[0]) {
            case 1: {
                ReplayStream stream({input.begin(), input.end()});
                ByteReader reader(stream);
                rdp::signInWithNla(reader, stream, rdp::Bytes(100, 1), account, "");
                break;
            }
            case 2: {
                rdp::Ntlm ntlm({}, rdp::makeAccount(account));
                ntlm.next({});
                ntlm.next(input);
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
                std::optional<Credentials> credentials;
                transport.secure(viewer, "", {}, credentials);
                break;
            }
            case 7: {
                const auto target = rdp::readRedirection(rdp::PduReader(input));
                if (target) target->endpoints({"pc", rdp::kDefaultPort});
                break;
            }
            case 6: drawPictures(rdp::PduReader(input)); break;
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
