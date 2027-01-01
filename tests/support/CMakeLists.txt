# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
add_library(solidvnc_test_support STATIC encoders.cpp fake_server.cpp pipe.cpp screens.cpp)
target_include_directories(solidvnc_test_support PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
  ${PROJECT_SOURCE_DIR}/src/rfb)
target_link_libraries(solidvnc_test_support PUBLIC solidvnc::rfb solidvnc::tls PRIVATE solidvnc_zlib
  solidvnc_zstd)
solidvnc_options(solidvnc_test_support)

add_library(solidvnc_ica_test_support STATIC color_script.cpp ica_server.cpp thinwire_screen.cpp)
target_include_directories(solidvnc_ica_test_support PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
  ${PROJECT_SOURCE_DIR}/src/ica)
target_link_libraries(solidvnc_ica_test_support PUBLIC solidvnc::ica)
solidvnc_options(solidvnc_ica_test_support)

add_library(solidvnc_rdp_test_support STATIC rdp_server.cpp bulk.cpp clear_codec.cpp graphics_server.cpp remote_fx.cpp)
target_include_directories(solidvnc_rdp_test_support PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
  ${PROJECT_SOURCE_DIR}/src/rdp ${PROJECT_SOURCE_DIR}/src/rdp/native)
target_link_libraries(solidvnc_rdp_test_support PUBLIC solidvnc::rdp_native)
solidvnc_options(solidvnc_rdp_test_support)
