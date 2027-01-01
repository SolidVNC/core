// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The algorithms of Mbed TLS that SolidVNC uses. Refer to docs/encryption.md.
#pragma once

#define TF_PSA_CRYPTO_CONFIG_VERSION 0x01000000

// Encryption of the data.
#define PSA_WANT_KEY_TYPE_AES 1
#define PSA_WANT_ALG_GCM 1
#define PSA_WANT_ALG_ECB_NO_PADDING 1
#define PSA_WANT_KEY_TYPE_CHACHA20 1
#define PSA_WANT_ALG_CHACHA20_POLY1305 1
// Only for the TLS method without a certificate, which has no better cipher.
#define PSA_WANT_ALG_CBC_NO_PADDING 1
#define PSA_WANT_ALG_SHA_1 1
// Only the password of a TURN server uses MD5 (RFC 8489).
#define PSA_WANT_ALG_MD5 1

// Hashes and keys.
#define PSA_WANT_ALG_SHA_256 1
#define PSA_WANT_ALG_SHA_384 1
#define PSA_WANT_ALG_SHA_512 1
#define PSA_WANT_ALG_HMAC 1
#define PSA_WANT_ALG_HKDF 1
#define PSA_WANT_ALG_HKDF_EXTRACT 1
#define PSA_WANT_ALG_HKDF_EXPAND 1
#define PSA_WANT_ALG_TLS12_PRF 1
#define PSA_WANT_KEY_TYPE_DERIVE 1
#define PSA_WANT_KEY_TYPE_HMAC 1
#define PSA_WANT_KEY_TYPE_RAW_DATA 1

// Key agreement.
#define PSA_WANT_ALG_ECDH 1
#define PSA_WANT_ECC_MONTGOMERY_255 1
#define PSA_WANT_ECC_SECP_R1_256 1
#define PSA_WANT_ECC_SECP_R1_384 1
#define PSA_WANT_ECC_SECP_R1_521 1

// Signatures.
#define PSA_WANT_ALG_ECDSA 1
#define PSA_WANT_ALG_DETERMINISTIC_ECDSA 1
#define PSA_WANT_KEY_TYPE_ECC_PUBLIC_KEY 1
#define PSA_WANT_KEY_TYPE_ECC_KEY_PAIR_BASIC 1
#define PSA_WANT_KEY_TYPE_ECC_KEY_PAIR_IMPORT 1
#define PSA_WANT_KEY_TYPE_ECC_KEY_PAIR_EXPORT 1
#define PSA_WANT_KEY_TYPE_ECC_KEY_PAIR_GENERATE 1
#define PSA_WANT_ALG_RSA_PKCS1V15_SIGN 1
#define PSA_WANT_ALG_RSA_PSS 1
#define PSA_WANT_KEY_TYPE_RSA_PUBLIC_KEY 1
#define PSA_WANT_KEY_TYPE_RSA_KEY_PAIR_BASIC 1
#define PSA_WANT_KEY_TYPE_RSA_KEY_PAIR_IMPORT 1
#define PSA_WANT_KEY_TYPE_RSA_KEY_PAIR_EXPORT 1

// Files with keys and certificates.
#define MBEDTLS_ASN1_PARSE_C
#define MBEDTLS_ASN1_WRITE_C
#define MBEDTLS_BASE64_C
#define MBEDTLS_PEM_PARSE_C
#define MBEDTLS_PEM_WRITE_C
#define MBEDTLS_PK_C
#define MBEDTLS_PK_PARSE_C
#define MBEDTLS_PK_WRITE_C
#define MBEDTLS_MD_C

// The system. src/tls/platform.cpp supplies the random data and the locks,
// because the functions of Mbed TLS do not operate on old Windows.
#define MBEDTLS_PLATFORM_C
#define MBEDTLS_PSA_CRYPTO_C
#define MBEDTLS_PSA_KEY_STORE_DYNAMIC
#define MBEDTLS_PSA_DRIVER_GET_ENTROPY
#define MBEDTLS_CTR_DRBG_C
#define MBEDTLS_THREADING_C
#define MBEDTLS_THREADING_ALT

// Speed. The code asks the processor for its AES instructions with CPUID,
// which the 386 and the first 486 do not have. Thus 32-bit programs use the
// instructions only if the compiler can use SSE2. The assembler of our 68k
// compiler does not accept the assembly code of Mbed TLS.
#if !defined(__m68k__)
#define MBEDTLS_HAVE_ASM
#endif
#define MBEDTLS_ECP_NIST_OPTIM
// 4 KB for each connection make AES-GCM 17% faster without AES instructions.
#define MBEDTLS_GCM_LARGE_TABLE
#if defined(__x86_64__) || defined(_M_X64) || defined(__SSE2__)
#define MBEDTLS_AESNI_C
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
#define MBEDTLS_AESCE_C
#endif
