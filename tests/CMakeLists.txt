# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial

# Add one test program for one library.
#
# Parameters:
#   name  The name of the library.
#   ARGN  The source files.
function(solidvnc_test name)
  add_executable(test_${name} main.cpp ${ARGN})
  target_link_libraries(test_${name} PRIVATE solidvnc_test_support solidvnc_doctest)
  target_compile_definitions(test_${name} PRIVATE
    TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
  solidvnc_options(test_${name})
  add_test(NAME ${name} COMMAND test_${name})
endfunction()

solidvnc_test(base base/test_base.cpp base/test_files.cpp base/test_relay.cpp
  base/test_session.cpp base/test_tcp.cpp)
solidvnc_test(rfb rfb/test_decoders.cpp rfb/test_encoders.cpp rfb/test_handshake.cpp
  rfb/test_messages.cpp rfb/test_recordings.cpp rfb/test_server.cpp)

solidvnc_test(ica ica/test_browser.cpp ica/test_framing.cpp)
target_link_libraries(test_ica PRIVATE solidvnc::ica)

solidvnc_test(tls tls/test_tls.cpp)
target_include_directories(test_tls PRIVATE ${PROJECT_SOURCE_DIR}/src/tls)
target_link_libraries(test_tls PRIVATE solidvnc_mbedtls)
