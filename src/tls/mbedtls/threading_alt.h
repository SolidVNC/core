// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The lock types of Mbed TLS. src/tls/platform.cpp has the functions.
#pragma once

typedef struct {
    void* handle;  // A std::mutex.
} mbedtls_platform_mutex_t;

typedef struct {
    void* handle;  // A std::condition_variable_any.
} mbedtls_platform_condition_variable_t;
