# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Two changes to the source of Mbed TLS. FetchContent runs this script one time,
# in the source directory.
#
# 1. Add the cipher suite TLS_ECDH_anon_WITH_AES_256_CBC_SHA, for the client
# only. TigerVNC servers use a method without a certificate as their default, and
# Mbed TLS does not have one.
# docs/encryption.md tells when SolidVNC offers this suite.
#
# 2. Accept a certificate without a name for its issuer. FreeRDP servers make
# such certificates. SolidVNC examines only the fingerprint.

# Replace one piece of text in a file. Stop if the file does not have it.
#
# Parameters:
#   file  The path of the file.
#   old   The text to find.
#   new   The text that replaces it.
function(replace_text file old new)
  file(READ "${file}" text)
  string(FIND "${text}" "${old}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "${file} is not the version of Mbed TLS that this script knows.")
  endif()
  string(REPLACE "${old}" "${new}" text "${text}")
  file(WRITE "${file}" "${text}")
endfunction()

# The suite operates as ECDHE-RSA, but without the certificate and the
# signature. 0xC019 is its number in the IANA list.
replace_text(library/ssl_ciphersuites.c
  "    { MBEDTLS_TLS_ECDHE_RSA_WITH_AES_256_CBC_SHA, "
  "    { 0xC019, \"TLS-ECDH-ANON-WITH-AES-256-CBC-SHA\",
      MBEDTLS_CIPHER_AES_256_CBC, MBEDTLS_MD_SHA1, MBEDTLS_KEY_EXCHANGE_ECDHE_RSA,
      0,
      MBEDTLS_SSL_VERSION_TLS1_2, MBEDTLS_SSL_VERSION_TLS1_2 },
    { MBEDTLS_TLS_ECDHE_RSA_WITH_AES_256_CBC_SHA, ")
foreach(function cert_req_allowed uses_srv_cert uses_server_signature)
  if(function STREQUAL "uses_server_signature")
    set(start "${function}(\n    const mbedtls_ssl_ciphersuite_t *info)\n{\n")
  else()
    set(start "${function}(const mbedtls_ssl_ciphersuite_t *info)\n{\n")
  endif()
  replace_text(library/ssl_ciphersuites_internal.h "${start}"
    "${start}    if (info->MBEDTLS_PRIVATE(id) == 0xC019) {\n        return 0;\n    }\n")
endforeach()

replace_text(library/x509_crt.c
  "    if ((ret = mbedtls_x509_get_name(&p, p + len, &crt->issuer)) != 0) {"
  "    if (len && (ret = mbedtls_x509_get_name(&p, p + len, &crt->issuer)) != 0) {")
