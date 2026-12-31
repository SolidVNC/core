// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <atomic>
#include <string>

#include "solidvnc/base/error.h"

namespace solidvnc {

/** The step that a session is in. */
enum class SessionState { Idle, Connecting, Authenticating, Connected, Ended };

/** The result of a session. */
struct SessionResult {
    EndReason reason = EndReason::Stopped;
    std::string message;
};

/**
 * The life of a connection, for the two sides of all protocols.
 *
 * run() does the handshake, uses the messages until the end, and changes an
 * exception to an end reason. A derived class supplies the protocol.
 *
 * Call run() in its own thread. The other public functions are safe in all
 * threads.
 */
class SessionBase {
public:
    SessionBase() = default;
    virtual ~SessionBase() = default;
    SessionBase(const SessionBase&) = delete;
    SessionBase& operator=(const SessionBase&) = delete;

    /**
     * Operate the session until it ends. Call this function one time only.
     * @return The cause of the end.
     */
    SessionResult run();

    /** End the session. The function does not wait for the end of run(). */
    void stop() noexcept;

    /** Get the current step. */
    SessionState state() const noexcept { return state_; }

protected:
    /** Do the handshake. The state is Connecting at the start. */
    virtual void open() = 0;

    /** Wait for one message from the other computer and use it. */
    virtual void step() = 0;

    /** Make open() and step() stop soon. Any thread can call this function. */
    virtual void interrupt() noexcept = 0;

    /** Release what the session uses. run() calls this function before the last state. */
    virtual void finish() noexcept {}

    /**
     * Tell the user of the session about a new step.
     * @param state  The new step.
     */
    virtual void stateChanged(SessionState state) = 0;

    /**
     * Go to a new step.
     * @param state  The new step.
     */
    void setState(SessionState state);

    /** Tell if stop() occurred. */
    bool stopping() const noexcept { return stopping_; }

private:
    std::atomic<SessionState> state_{SessionState::Idle};
    std::atomic<bool> stopping_{false};
};

}  // namespace solidvnc
