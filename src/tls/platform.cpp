// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The functions of the operating system that Mbed TLS uses.
#include <mbedtls/error.h>
#include <mbedtls/platform.h>
#include <mbedtls/ssl.h>
#include <mbedtls/threading.h>

#include <condition_variable>
#include <mutex>
#include <new>

#include "crypto.h"
#include "system.h"
#include "solidvnc/base/error.h"
#include "solidvnc/tls/random.h"

#ifdef _WIN32
#include <windows.h>
#include <wincrypt.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace solidvnc::tls {
namespace {

using Condition = std::condition_variable_any;

/** The message for a computer without a source. */
constexpr const char* kNoRandomNumbers =
    "This computer has no source of secure random numbers. "
#ifdef SOLIDVNC_SIMPLE_SYSTEM
    "Start SolidVNC one time and connect, to make them.";
#else
    "On Windows 95, install Internet Explorer 3.02 or later.";
#endif

/**
 * Get the C++ object of a lock.
 * @param lock  The lock of Mbed TLS.
 */
std::mutex& mutexOf(mbedtls_platform_mutex_t* lock) {
    return *static_cast<std::mutex*>(lock->handle);
}

/**
 * Get the C++ object of a condition.
 * @param condition  The condition of Mbed TLS.
 */
Condition& conditionOf(mbedtls_platform_condition_variable_t* condition) {
    return *static_cast<Condition*>(condition->handle);
}

/**
 * Make the C++ object of a lock or of a condition.
 * @tparam Object  The C++ type.
 * @param item     The item of Mbed TLS.
 * @return 0, or an error code if there is no memory.
 */
template <class Object, class Item>
int create(Item* item) {
    item->handle = new (std::nothrow) Object;
    return item->handle ? 0 : MBEDTLS_ERR_THREADING_USAGE_ERROR;
}

/**
 * Delete the C++ object of a lock or of a condition.
 * @tparam Object  The C++ type.
 * @param item     The item of Mbed TLS.
 */
template <class Object, class Item>
void destroy(Item* item) {
    delete static_cast<Object*>(item->handle);
    item->handle = nullptr;
}

/** Give our locks to Mbed TLS. */
void setLocks() {
    using Lock = mbedtls_platform_mutex_t;
    using Signal = mbedtls_platform_condition_variable_t;
    mbedtls_threading_set_alt(
        create<std::mutex, Lock>, destroy<std::mutex, Lock>,
        [](Lock* lock) { return mutexOf(lock).lock(), 0; },
        [](Lock* lock) { return mutexOf(lock).unlock(), 0; },
        create<Condition, Signal>, destroy<Condition, Signal>,
        [](Signal* condition) { return conditionOf(condition).notify_one(), 0; },
        [](Signal* condition) { return conditionOf(condition).notify_all(), 0; },
        [](Signal* condition, Lock* lock) {
            // The caller has the lock, and wait() uses it as it is.
            return conditionOf(condition).wait(mutexOf(lock)), 0;
        });
}

}  // namespace

void useCrypto() {
    static const psa_status_t status = [] {
        setLocks();
        // The first call makes a list without a lock, thus it must be here.
        mbedtls_ssl_list_ciphersuites();
        return psa_crypto_init();
    }();
    if (status == PSA_ERROR_INSUFFICIENT_ENTROPY) {
        throw EncryptionError(kNoRandomNumbers);
    }
    if (status != PSA_SUCCESS) throw EncryptionError("The encryption library did not start.");
}

void check(int result, const char* action) {
    if (result >= 0) return;
    char text[128] = "";
    mbedtls_strerror(result, text, sizeof text);
    throw EncryptionError(std::string("Cannot ") + action + ": " + text);
}

#ifndef SOLIDVNC_SIMPLE_SYSTEM  // Refer to random_user.cpp.
bool randomReady() { return true; }

double addRandomEvent(std::uint32_t) { return 1; }
#endif

#ifdef _WIN32

bool systemRandom(std::span<unsigned char> out) {
    // Not all versions of Windows have these functions, thus the program
    // must not import them.
    const HMODULE library = LoadLibraryA("advapi32.dll");
    if (library == nullptr) return false;
    const auto size = static_cast<DWORD>(out.size());

    // RtlGenRandom, from Windows XP.
    using Generate = BOOLEAN(WINAPI*)(void*, ULONG);
    const auto generate = reinterpret_cast<Generate>(
        reinterpret_cast<void*>(GetProcAddress(library, "SystemFunction036")));
    if (generate != nullptr) return generate(out.data(), size) != 0;

    // CryptoAPI, from Windows 95 OSR2 and Windows NT 4.0.
    using Acquire = BOOL(WINAPI*)(HCRYPTPROV*, LPCSTR, LPCSTR, DWORD, DWORD);
    using Random = BOOL(WINAPI*)(HCRYPTPROV, DWORD, BYTE*);
    using Release = BOOL(WINAPI*)(HCRYPTPROV, DWORD);
    const auto acquire = reinterpret_cast<Acquire>(
        reinterpret_cast<void*>(GetProcAddress(library, "CryptAcquireContextA")));
    const auto random = reinterpret_cast<Random>(
        reinterpret_cast<void*>(GetProcAddress(library, "CryptGenRandom")));
    const auto release = reinterpret_cast<Release>(
        reinterpret_cast<void*>(GetProcAddress(library, "CryptReleaseContext")));
    HCRYPTPROV provider = 0;
    if (!acquire || !random || !release ||
        !acquire(&provider, nullptr, nullptr, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT)) {
        return false;
    }
    const bool done = random(provider, size, out.data()) != 0;
    release(provider, 0);
    return done;
}

#elif !defined(SOLIDVNC_SIMPLE_SYSTEM)

bool systemRandom(std::span<unsigned char> out) {
    const int file = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (file < 0) return false;
    while (!out.empty()) {
        const ssize_t got = read(file, out.data(), out.size());
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) break;
        out = out.subspan(static_cast<std::size_t>(got));
    }
    close(file);
    return out.empty();
}

#endif

}  // namespace solidvnc::tls

/**
 * Supply random numbers to Mbed TLS, which calls this function.
 * @param flags   Not used. It must be 0.
 * @param bits    Receives the number of random bits.
 * @param output  The destination.
 * @param size    The number of bytes.
 * @return 0, or an error code.
 */
extern "C" int mbedtls_platform_get_entropy(psa_driver_get_entropy_flags_t flags, size_t* bits,
                                            unsigned char* output, size_t size) {
    if (flags != 0) return PSA_ERROR_NOT_SUPPORTED;
    if (!solidvnc::tls::systemRandom({output, size})) return PSA_ERROR_INSUFFICIENT_ENTROPY;
    *bits = size * 8;
    return 0;
}
