// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The names that some operating systems do not have.
#pragma once

// Mac OS X 10.4 does not have this flag. The programs for it start other
// programs only with files that these can read.
#if !defined(_WIN32) && !defined(O_CLOEXEC)
#define O_CLOEXEC 0
#endif
