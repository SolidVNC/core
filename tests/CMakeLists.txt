# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial

# Add one test program for one library.
#
# Parameters:
#   name  The name of the library.
#   ARGN  The source files.
function(solidvnc_test name)
  # On the classic Mac OS, the data is next to the program. Refer to tests/classic/run.py.
  set(data "${CMAKE_CURRENT_SOURCE_DIR}/data")
  if(solidvnc_classic_mac)
    set(data data)
  endif()
  add_executable(test_${name} main.cpp ${ARGN})
  target_link_libraries(test_${name} PRIVATE solidvnc_test_support solidvnc_doctest)
  target_compile_definitions(test_${name} PRIVATE
    TEST_DATA_DIR="${data}")
  solidvnc_options(test_${name})
  add_test(NAME ${name} COMMAND test_${name})
endfunction()

solidvnc_test(base base/test_base.cpp base/test_block_heap.cpp base/test_files.cpp base/test_math.cpp base/test_relay.cpp
  base/test_session.cpp base/test_tcp.cpp base/test_wake.cpp)
target_link_libraries(test_base PRIVATE solidvnc_heap)
solidvnc_test(rfb rfb/test_decoders.cpp rfb/test_encoders.cpp rfb/test_file_table.cpp
  rfb/test_handshake.cpp rfb/test_messages.cpp rfb/test_peer_channel.cpp
  rfb/test_recordings.cpp rfb/test_server.cpp rfb/test_sign_in.cpp
  rfb/test_video_finder.cpp
  rfb/test_video_rate.cpp)

solidvnc_test(video video/test_h264.cpp video/test_nv12.cpp video/test_system_codec.cpp)
target_include_directories(test_video PRIVATE ${PROJECT_SOURCE_DIR}/src/video)
target_link_libraries(test_video PRIVATE solidvnc::video)

solidvnc_test(sso sso/test_json.cpp sso/test_kerberos.cpp sso/test_open_id.cpp)
target_include_directories(test_sso PRIVATE ${PROJECT_SOURCE_DIR}/src/sso)
target_link_libraries(test_sso PRIVATE solidvnc::sso solidvnc::tls solidvnc_mbedtls)

solidvnc_test(record record/test_record.cpp)
target_link_libraries(test_record PRIVATE solidvnc::record)

solidvnc_test(print print/test_page_images.cpp)
target_include_directories(test_print PRIVATE ${PROJECT_SOURCE_DIR}/src/rfb)
target_link_libraries(test_print PRIVATE solidvnc::print)

solidvnc_test(policy policy/test_policy.cpp)
target_include_directories(test_policy PRIVATE ${PROJECT_SOURCE_DIR}/src/policy)
target_link_libraries(test_policy PRIVATE solidvnc::policy)

solidvnc_test(p2p p2p/test_direct_connection.cpp p2p/test_gateway.cpp p2p/test_path_finder.cpp p2p/test_stun.cpp
  p2p/test_transport.cpp p2p/test_turn_tunnel.cpp)
target_include_directories(test_p2p PRIVATE ${PROJECT_SOURCE_DIR}/src/p2p)
target_link_libraries(test_p2p PRIVATE solidvnc::p2p)

solidvnc_test(ica ica/test_browser.cpp ica/test_color_bitmap.cpp
  ica/test_color_thinwire.cpp ica/test_formats.cpp ica/test_framing.cpp
  ica/test_input.cpp
  ica/test_layers.cpp ica/test_session.cpp ica/test_thinwire.cpp)
target_link_libraries(test_ica PRIVATE solidvnc_ica_test_support)

solidvnc_test(tls tls/test_tls.cpp)
target_include_directories(test_tls PRIVATE ${PROJECT_SOURCE_DIR}/src/tls)
target_link_libraries(test_tls PRIVATE solidvnc_mbedtls)

solidvnc_test(rdp rdp/test_bitmap.cpp rdp/test_clipboard.cpp
  rdp/test_dynamic_channels.cpp rdp/test_graphics.cpp rdp/test_input.cpp
  rdp/test_redirection.cpp rdp/test_session.cpp rdp/test_sign_in.cpp rdp/test_sound.cpp)
target_link_libraries(test_rdp PRIVATE solidvnc_rdp_test_support)

# FreeRDP is an independent implementation. Only this test uses it.
option(SOLIDVNC_COMPARE_RDP "Compare the RDP pictures with those of FreeRDP 3 on this computer" OFF)
if(SOLIDVNC_COMPARE_RDP)
  find_package(WinPR 3 REQUIRED CONFIG)
  find_package(FreeRDP 3 REQUIRED CONFIG)
  solidvnc_test(rdp_compare rdp_compare/test_codecs.cpp rdp_compare/test_graphics.cpp)
  target_link_libraries(test_rdp_compare PRIVATE solidvnc_rdp_test_support freerdp winpr)
endif()

solidvnc_test(files files/test_exchange.cpp files/test_local_files.cpp)
target_link_libraries(test_files PRIVATE solidvnc::files)
