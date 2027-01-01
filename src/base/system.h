// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Names for the properties of the operating systems.
#pragma once

/** The classic Mac OS: System 7 to Mac OS 9. Mac OS X does not have this name. */
#ifdef macintosh
#define SOLIDVNC_CLASSIC_MAC
#endif

/**
 * A thread operates until it waits, and no other thread interrupts it. Thus a
 * thread with much work must let the other threads operate.
 */
#if defined(__MSDOS__) || defined(SOLIDVNC_CLASSIC_MAC)
#define SOLIDVNC_COOPERATIVE_THREADS
#endif

/** The system has no random numbers, and the user makes them. */
#if defined(__MSDOS__) || defined(SOLIDVNC_CLASSIC_MAC)
#define SOLIDVNC_USER_RANDOM
#endif

// Mac OS X 10.4 does not have this flag. The programs for it start other
// programs only with files that these can read.
#if !defined(_WIN32) && !defined(O_CLOEXEC)
#define O_CLOEXEC 0
#endif
