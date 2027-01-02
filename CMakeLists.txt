# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
cmake_minimum_required(VERSION 3.24)
project(solidvnc-core VERSION 0.1.0 LANGUAGES C CXX)

option(SOLIDVNC_TESTS "Build the tests" ${PROJECT_IS_TOP_LEVEL})
option(SOLIDVNC_BENCH "Build the benchmarks" OFF)
option(SOLIDVNC_FUZZ "Build the fuzz tests (clang only)" OFF)
option(SOLIDVNC_TOOLS "Build the test client" ${PROJECT_IS_TOP_LEVEL})
option(SOLIDVNC_RDP "Build the RDP library, which needs FreeRDP 3" OFF)
option(SOLIDVNC_WERROR "Stop the build on a compiler warning" OFF)
option(SOLIDVNC_SYSTEM_ZLIB "Use the zlib of the system" OFF)
set(SOLIDVNC_SANITIZE "" CACHE STRING "Sanitizers for all targets, for example address,undefined")

if(SOLIDVNC_SANITIZE)
  add_compile_options(-fsanitize=${SOLIDVNC_SANITIZE} -fno-sanitize-recover=all -g)
  add_link_options(-fsanitize=${SOLIDVNC_SANITIZE})
endif()
if(SOLIDVNC_FUZZ)
  # The libraries must have the coverage data that the fuzzer reads.
  add_compile_options(-fsanitize=fuzzer-no-link)
endif()

string(REGEX MATCH "-msdos" solidvnc_dos "${CLANG_RETRO_TRIPLE}")
string(REGEX MATCH "^(m68k|powerpc)-apple-macos9?$" solidvnc_classic_mac "${CLANG_RETRO_TRIPLE}")
if(solidvnc_dos OR solidvnc_classic_mac)
  # It has no accounts, no random numbers, and threads that operate until they wait.
  set(solidvnc_simple_system ON)
endif()

find_package(Threads REQUIRED)
include(cmake/dependencies.cmake)
include(cmake/targets.cmake)

solidvnc_library(base
  src/base/approval.cpp
  src/base/byte_reader.cpp
  src/base/disk_file.cpp
  src/base/disk_stream.cpp
  src/base/endpoint.cpp
  src/base/files.cpp
  src/base/framebuffer.cpp
  src/base/identity.cpp
  src/base/peer_files.cpp
  src/base/recording.cpp
  src/base/relay.cpp
  src/base/session.cpp
  src/base/sign_in.cpp
  src/base/socket.cpp
  src/base/tcp_listener.cpp
  src/base/tcp_stream.cpp
  src/base/text.cpp
  src/base/udp_socket.cpp
  src/base/unicode.cpp)
target_link_libraries(solidvnc_base PUBLIC Threads::Threads)

# The memory functions for old systems. The other systems build the heap for the tests.
add_library(solidvnc_heap STATIC EXCLUDE_FROM_ALL src/base/block_heap.cpp)
target_include_directories(solidvnc_heap PUBLIC src/base)
solidvnc_options(solidvnc_heap)
if(solidvnc_simple_system)
  add_library(solidvnc_malloc STATIC src/base/malloc.cpp)
  if(solidvnc_classic_mac)
    target_compile_definitions(solidvnc_malloc PRIVATE SOLIDVNC_CLASSIC_MAC)
  endif()
  target_link_libraries(solidvnc_malloc PRIVATE solidvnc_heap)
  solidvnc_options(solidvnc_malloc)
  target_link_libraries(solidvnc_base PUBLIC solidvnc_malloc)
  target_compile_definitions(solidvnc_base PUBLIC SOLIDVNC_SIMPLE_SYSTEM)
endif()
if(solidvnc_dos)
  # On DOS, the network functions are not a part of the C library.
  target_link_libraries(solidvnc_base PUBLIC socket)
endif()
if(solidvnc_classic_mac)
  target_sources(solidvnc_base PRIVATE src/base/classic_mac.cpp)
  # std::thread calls this function of classic_mac.cpp, which gives a larger stack.
  target_compile_definitions(solidvnc_base PUBLIC SOLIDVNC_CLASSIC_MAC pthread_create=solidvnc_create_thread)
endif()
if(WIN32)
  target_link_libraries(solidvnc_base PRIVATE wsock32)
  # Windows 95 has no Unicode functions. All other systems use them.
  if(NOT CLANG_RETRO_TARGET STREQUAL "win95")
    set_source_files_properties(src/base/disk_file.cpp src/base/files.cpp PROPERTIES
      COMPILE_DEFINITIONS "UNICODE;_UNICODE")
  endif()
endif()

# The file transfers between two SolidVNC computers, without the network.
solidvnc_library(files
  src/files/file_exchange.cpp
  src/files/local_files.cpp)
target_include_directories(solidvnc_files PRIVATE ${PROJECT_SOURCE_DIR}/src/base)
target_link_libraries(solidvnc_files PUBLIC solidvnc::base)

# Single sign-on: the tokens for the sign-in.
if(WIN32)
  set(solidvnc_kerberos sspi)
  set(solidvnc_http windows)
elseif(solidvnc_simple_system)
  set(solidvnc_kerberos none)
  set(solidvnc_http none)
else()
  set(solidvnc_kerberos gssapi)
  set(solidvnc_http curl)
endif()
solidvnc_library(sso
  src/sso/http_${solidvnc_http}.cpp
  src/sso/json.cpp
  src/sso/kerberos.cpp
  src/sso/kerberos_${solidvnc_kerberos}.cpp
  src/sso/open_id.cpp
  src/sso/signature.cpp)
target_include_directories(solidvnc_sso PRIVATE ${PROJECT_SOURCE_DIR}/src/tls)
target_link_libraries(solidvnc_sso PUBLIC solidvnc::base PRIVATE solidvnc::tls solidvnc_mbedtls)
if(solidvnc_http STREQUAL "curl")
  target_link_libraries(solidvnc_sso PRIVATE ${CMAKE_DL_LIBS})
endif()

solidvnc_library(tls
  src/tls/identity.cpp
  src/tls/platform.cpp
  src/tls/tls_stream.cpp)
target_link_libraries(solidvnc_tls PUBLIC solidvnc::base PRIVATE solidvnc_mbedtls)
target_include_directories(solidvnc_tls PRIVATE ${PROJECT_SOURCE_DIR}/src/base)
if(solidvnc_simple_system)
  target_sources(solidvnc_tls PRIVATE src/tls/random_user.cpp)
endif()

# Direct connections between two computers that are behind routers.
solidvnc_library(p2p
  src/p2p/congestion.cpp
  src/p2p/datagram_sockets.cpp
  src/p2p/direct_connection.cpp
  src/p2p/gateway.cpp
  src/p2p/gateway_link.cpp
  src/p2p/gateway_messages.cpp
  src/p2p/offer.cpp
  src/p2p/path_finder.cpp
  src/p2p/stun.cpp
  src/p2p/transport.cpp
  src/p2p/turn_tunnel.cpp)
target_include_directories(solidvnc_p2p PRIVATE ${PROJECT_SOURCE_DIR}/src/base ${PROJECT_SOURCE_DIR}/src/tls)
target_link_libraries(solidvnc_p2p PUBLIC solidvnc::base PRIVATE solidvnc::tls solidvnc_mbedtls)

# The H.264 functions of the operating system.
if(ANDROID)
  set(solidvnc_video android)
elseif(CMAKE_SYSTEM_NAME MATCHES "Linux|BSD" AND NOT solidvnc_dos)
  set(solidvnc_video gstreamer)
elseif(WIN32 AND NOT CLANG_RETRO_TARGET STREQUAL "win95")
  set(solidvnc_video windows)
elseif(APPLE)
  include(CheckIncludeFileCXX)
  check_include_file_cxx(VideoToolbox/VideoToolbox.h SOLIDVNC_HAS_VIDEOTOOLBOX)
  if(SOLIDVNC_HAS_VIDEOTOOLBOX)
    set(solidvnc_video apple)
  else()
    set(solidvnc_video none)
  endif()
else()
  set(solidvnc_video none)
endif()
solidvnc_library(video
  src/video/h264.cpp
  src/video/nv12.cpp
  src/video/system_${solidvnc_video}.cpp)
target_link_libraries(solidvnc_video PUBLIC solidvnc::base)
if(solidvnc_video STREQUAL "gstreamer")
  target_link_libraries(solidvnc_video PRIVATE ${CMAKE_DL_LIBS})
elseif(solidvnc_video STREQUAL "android")
  target_link_libraries(solidvnc_video PRIVATE mediandk)
elseif(solidvnc_video STREQUAL "apple")
  target_link_libraries(solidvnc_video PRIVATE "-framework VideoToolbox" "-framework CoreMedia"
    "-framework CoreVideo" "-framework CoreFoundation")
endif()

solidvnc_library(rfb
  src/rfb/client_session.cpp
  src/rfb/damage_map.cpp
  src/rfb/decoders.cpp
  src/rfb/deflate_writer.cpp
  src/rfb/des.cpp
  src/rfb/encoders.cpp
  src/rfb/expanding_reader.cpp
  src/rfb/file_table.cpp
  src/rfb/pixel_format.cpp
  src/rfb/security.cpp
  src/rfb/sign_in_attempts.cpp
  src/rfb/solid_sign_in.cpp
  src/rfb/peer_channel.cpp
  src/rfb/server_screen.cpp
  src/rfb/server_session.cpp
  src/rfb/server_sign_in.cpp
  src/rfb/sound_codec.cpp
  src/rfb/sound_messages.cpp
  src/rfb/video_decoder.cpp
  src/rfb/video_finder.cpp
  src/rfb/video_rate.cpp
  src/rfb/video_sender.cpp
  src/rfb/zstd_codec.cpp)
target_include_directories(solidvnc_rfb PRIVATE ${PROJECT_SOURCE_DIR}/src/video)
target_link_libraries(solidvnc_rfb PUBLIC solidvnc::base solidvnc::tls solidvnc::video PRIVATE solidvnc_zlib
  solidvnc_zstd solidvnc_opus)

solidvnc_library(record
  src/record/player.cpp
  src/record/recorder.cpp
  src/record/recording_file.cpp)
# The recordings use the encodings of VNC.
target_include_directories(solidvnc_record PRIVATE ${PROJECT_SOURCE_DIR}/src/rfb)
target_link_libraries(solidvnc_record PUBLIC solidvnc::rfb)

# The pages of a print job as pictures.
solidvnc_library(print
  src/print/page_images.cpp)
# The pages use the zstd functions of VNC.
target_include_directories(solidvnc_print PRIVATE ${PROJECT_SOURCE_DIR}/src/rfb)
target_link_libraries(solidvnc_print PUBLIC solidvnc::rfb)

# The settings that the administrator of an organization makes.
if(WIN32)
  set(solidvnc_places windows)
elseif(solidvnc_simple_system OR ANDROID OR CMAKE_SYSTEM_NAME STREQUAL "iOS")
  set(solidvnc_places none)
elseif(APPLE AND NOT CLANG_RETRO_TRIPLE MATCHES "macosx10")  # Mac OS X 10.4 has no profiles.
  set(solidvnc_places apple)
else()
  set(solidvnc_places files)
endif()
solidvnc_library(policy
  src/policy/places_${solidvnc_places}.cpp
  src/policy/policy.cpp
  src/policy/template.cpp)
target_include_directories(solidvnc_policy PRIVATE ${PROJECT_SOURCE_DIR}/src/base)
target_link_libraries(solidvnc_policy PUBLIC solidvnc::base)
if(WIN32)
  target_link_libraries(solidvnc_policy PRIVATE advapi32)
  # Windows 95 has no Unicode functions.
  if(NOT CLANG_RETRO_TARGET STREQUAL "win95")
    target_compile_definitions(solidvnc_policy PRIVATE UNICODE _UNICODE)
  endif()
elseif(solidvnc_places STREQUAL "apple")
  target_link_libraries(solidvnc_policy PRIVATE "-framework CoreFoundation")
endif()

solidvnc_library(ica
  src/ica/bitmap.cpp
  src/ica/browser.cpp
  src/ica/canvas.cpp
  src/ica/client_session.cpp
  src/ica/color_bitmap.cpp
  src/ica/color_thinwire.cpp
  src/ica/commands.cpp
  src/ica/expander.cpp
  src/ica/framing.cpp
  src/ica/input.cpp
  src/ica/layers.cpp
  src/ica/modules.cpp
  src/ica/object_cache.cpp
  src/ica/object_ring.cpp
  src/ica/palette_thinwire.cpp
  src/ica/pixel_line.cpp
  src/ica/thinwire.cpp
  src/ica/thinwire_bitmaps.cpp
  src/ica/thinwire_copies.cpp
  src/ica/thinwire_lines.cpp
  src/ica/thinwire_text.cpp
  src/ica/transport.cpp
  src/ica/wire_reader.cpp)
target_link_libraries(solidvnc_ica PUBLIC solidvnc::base)

# Our own RDP client. It will replace solidvnc_rdp, which uses FreeRDP.
solidvnc_library(rdp_native
  src/rdp/input.cpp
  src/rdp/pointer.cpp
  src/rdp/samples.cpp
  src/rdp/windows_text.cpp
  src/rdp/native/bitmap.cpp
  src/rdp/native/clipboard_channel.cpp
  src/rdp/native/credssp.cpp
  src/rdp/native/der.cpp
  src/rdp/native/desktop.cpp
  src/rdp/native/display_channel.cpp
  src/rdp/native/dynamic_channels.cpp
  src/rdp/native/graphics/bulk.cpp
  src/rdp/native/graphics/clear_codec.cpp
  src/rdp/native/graphics/graphics_channel.cpp
  src/rdp/native/graphics/nscodec.cpp
  src/rdp/native/graphics/planar.cpp
  src/rdp/native/graphics/progressive.cpp
  src/rdp/native/graphics/remote_fx.cpp
  src/rdp/native/graphics/tiles.cpp
  src/rdp/native/graphics/wavelet.cpp
  src/rdp/native/license.cpp
  src/rdp/native/mcs.cpp
  src/rdp/native/native_session.cpp
  src/rdp/native/ntlm.cpp
  src/rdp/native/old_crypto.cpp
  src/rdp/native/pdu.cpp
  src/rdp/native/pointers.cpp
  src/rdp/native/redirection.cpp
  src/rdp/native/share.cpp
  src/rdp/native/sound_player.cpp
  src/rdp/native/transport.cpp
  src/rdp/native/virtual_channel.cpp)
target_include_directories(solidvnc_rdp_native PRIVATE ${PROJECT_SOURCE_DIR}/src/rdp
  ${PROJECT_SOURCE_DIR}/src/tls)
target_link_libraries(solidvnc_rdp_native PUBLIC solidvnc::base solidvnc::tls
  PRIVATE solidvnc::sso solidvnc_mbedtls)

if(SOLIDVNC_RDP)
  include(cmake/freerdp.cmake)
  solidvnc_library(rdp
    src/rdp/client_session.cpp
    src/rdp/clipboard.cpp
    src/rdp/engine.cpp
    src/rdp/errors.cpp
    src/rdp/sound.cpp)
  # The two clients share the keys, the mouse and the usual pointer.
  target_link_libraries(solidvnc_rdp PUBLIC solidvnc::base
    PRIVATE solidvnc::rdp_native solidvnc::tls solidvnc_freerdp)
endif()

if(SOLIDVNC_TOOLS)
  add_subdirectory(tools)
endif()
if(SOLIDVNC_TESTS OR SOLIDVNC_BENCH OR SOLIDVNC_FUZZ)
  add_subdirectory(tests/support)
endif()
if(SOLIDVNC_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
if(SOLIDVNC_BENCH)
  add_subdirectory(bench)
endif()
if(SOLIDVNC_FUZZ)
  add_subdirectory(fuzz)
endif()
