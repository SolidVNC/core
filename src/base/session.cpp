// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/base/session.h"

#include <new>

namespace solidvnc {

SessionResult SessionBase::run() {
    SessionResult result;
    try {
        setState(SessionState::Connecting);
        if (!stopping_) open();
        if (!stopping_) setState(SessionState::Connected);
        while (!stopping_) step();
    } catch (const Error& error) {
        result = {error.reason(), error.what()};
    } catch (const std::bad_alloc&) {
        result = {EndReason::LimitExceeded, "This computer does not have sufficient memory."};
    } catch (const std::exception& error) {
        result = {EndReason::InternalError, error.what()};
    }
    // An error after stop() is only the effect of the closed connection.
    if (stopping_) result = {};
    interrupt();
    finish();
    setState(SessionState::Ended);
    return result;
}

void SessionBase::stop() noexcept {
    stopping_ = true;
    interrupt();
}

void SessionBase::setState(SessionState state) {
    state_ = state;
    stateChanged(state);
}

template <class Action>
bool Session::sendNow(Action action) {
    if (state() != SessionState::Connected || stopping()) return false;
    try {
        return action();
    } catch (const NetworkError&) {
        // The thread of run() finds the same failure and reports it.
        return false;
    }
}

template <class Action>
bool Session::sendInput(Action action) {
    return !viewOnly_ && sendNow([&] {
        action();
        return true;
    });
}

bool Session::sendChat(std::string_view text) {
    return has(features(), Feature::Chat) && sendNow([&] { return doSendChat(text); });
}

bool Session::sendKey(std::uint32_t keysym, bool down) {
    return sendInput([&] { doSendKey(keysym, down); });
}

bool Session::sendPointer(Point position, std::uint8_t buttons) {
    return sendInput([&] { doSendPointer(position, buttons); });
}

bool Session::sendClipboard(std::string_view text) {
    return has(features(), Feature::Clipboard) && sendInput([&] { doSendClipboard(text); });
}

bool Session::requestDesktopSize(Size size) {
    if (!has(features(), Feature::DesktopResize) || size.width <= 0 || size.height <= 0) {
        return false;
    }
    return sendInput([&] { doRequestDesktopSize(size); });
}

}  // namespace solidvnc
