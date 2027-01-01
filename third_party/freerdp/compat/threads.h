// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// FreeRDP uses only thread_local from this C11 header, which Windows does
// not have.
#pragma once
#ifndef __cplusplus
#define thread_local _Thread_local
#endif
