# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Mbed TLS, for encrypted connections. Our own list of files replaces the
# build files of Mbed TLS, which make system checks and need Python.
# The archive of the release also has the generated files of the library.
FetchContent_Declare(mbedtls
  URL https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-4.1.2/mbedtls-4.1.2.tar.bz2
  URL_HASH SHA256=392215e5e4846df04e2f4c4516079303bd73edde837d8f3e68fb4d4d7ddf0126
  DOWNLOAD_EXTRACT_TIMESTAMP OFF
  PATCH_COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_LIST_DIR}/mbedtls-anonymous.cmake
  SOURCE_SUBDIR solidvnc-not-used
  EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(mbedtls)

set(_crypto ${mbedtls_SOURCE_DIR}/tf-psa-crypto)
# All files are safe to compile: the configuration removes the code of the
# parts that SolidVNC does not use.
file(GLOB _mbedtls_sources
  ${mbedtls_SOURCE_DIR}/library/ssl_*.c
  ${mbedtls_SOURCE_DIR}/library/x509*.c
  ${_crypto}/core/*.c
  ${_crypto}/dispatch/*.c
  ${_crypto}/drivers/builtin/src/*.c
  ${_crypto}/extras/md.c
  ${_crypto}/extras/pk*.c
  ${_crypto}/platform/*.c
  ${_crypto}/utilities/*.c)
list(APPEND _mbedtls_sources ${mbedtls_SOURCE_DIR}/library/error.c)

add_library(solidvnc_mbedtls STATIC ${_mbedtls_sources})
target_include_directories(solidvnc_mbedtls SYSTEM
  PUBLIC
    ${PROJECT_SOURCE_DIR}/src/tls/mbedtls
    ${mbedtls_SOURCE_DIR}/include
    ${_crypto}/include
    ${_crypto}/drivers/builtin/include
  PRIVATE
    ${mbedtls_SOURCE_DIR}/library
    ${_crypto}/core
    ${_crypto}/dispatch
    ${_crypto}/drivers/builtin/src
    ${_crypto}/extras
    ${_crypto}/platform
    ${_crypto}/utilities)
target_compile_definitions(solidvnc_mbedtls PUBLIC
  MBEDTLS_CONFIG_FILE="tls_config.h"
  TF_PSA_CRYPTO_CONFIG_FILE="crypto_config.h")
# Windows 95 to XP do not have inet_pton(). This name selects the function of
# Mbed TLS that replaces it.
target_compile_definitions(solidvnc_mbedtls PRIVATE MBEDTLS_TEST_SW_INET_PTON=)
