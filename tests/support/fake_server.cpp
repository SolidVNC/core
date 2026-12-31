// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "fake_server.h"

namespace solidvnc::test {

ServerScript& ServerScript::handshake(Size size, std::string_view name) {
    text("RFB 003.008\n").u8(1).u8(1).u32(0);
    return init(size, name);
}

ServerScript& ServerScript::init(Size size, std::string_view name) {
    u16(static_cast<std::uint16_t>(size.width)).u16(static_cast<std::uint16_t>(size.height));
    pad(16).u32(static_cast<std::uint32_t>(name.size())).text(name);
    return *this;
}

ServerScript& ServerScript::update(std::uint16_t rectangles) {
    u8(0).pad(1).u16(rectangles);
    return *this;
}

ServerScript& ServerScript::rectangle(const Rect& area, std::int32_t encoding) {
    u16(static_cast<std::uint16_t>(area.x)).u16(static_cast<std::uint16_t>(area.y));
    u16(static_cast<std::uint16_t>(area.width)).u16(static_cast<std::uint16_t>(area.height));
    s32(encoding);
    return *this;
}

ServerScript& ServerScript::pixels(Encoder& encoder, const Framebuffer& picture,
                                   const Rect& area) {
    rectangle(area, encoder.encoding());
    encoder.encode(picture, area, *this);
    return *this;
}

bool EventLog::onSecurity(const SecurityInfo& info) {
    security.push_back(info);
    return acceptSecurity;
}

bool EventLog::onIdentity(const ServerIdentity& identity) {
    identities.push_back(identity);
    return acceptIdentity;
}

std::optional<Credentials> EventLog::onCredentials(const CredentialRequest& request) {
    requests.push_back(request.needsUserName);
    if (!password) return std::nullopt;
    return Credentials{userName, *password};
}

void EventLog::onLayoutChanged(Size size, const std::vector<Monitor>& list) {
    sizes.push_back(size);
    monitors = list;
}

void EventLog::onUpdate(const Framebuffer& picture, const std::vector<Rect>& areas) {
    ++updates;
    last = picture;
    damage = areas;
}

Played playScript(std::span<const std::uint8_t> server, SessionListener& log,
                  rfb::ClientOptions options) {
    auto stream = std::make_unique<ReplayStream>(
        std::vector<std::uint8_t>(server.begin(), server.end()));
    const ReplayStream& replay = *stream;
    rfb::ClientSession session(std::move(stream), log, std::move(options));
    Played played;
    played.result = session.run();
    played.written = replay.written();
    return played;
}

}  // namespace solidvnc::test
