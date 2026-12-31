# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
add_executable(bench_decoders bench_decoders.cpp)
target_link_libraries(bench_decoders PRIVATE solidvnc_test_support)
solidvnc_options(bench_decoders)

add_executable(bench_tls bench_tls.cpp)
target_include_directories(bench_tls PRIVATE ${PROJECT_SOURCE_DIR}/src/tls)
target_link_libraries(bench_tls PRIVATE solidvnc_test_support solidvnc_mbedtls)
solidvnc_options(bench_tls)
