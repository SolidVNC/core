# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
foreach(name bench_decoders bench_encoders bench_files bench_ica bench_p2p bench_print bench_rdp
    bench_record bench_tls bench_video)
  add_executable(${name} ${name}.cpp)
  target_link_libraries(${name} PRIVATE solidvnc_test_support)
  solidvnc_options(${name})
endforeach()
target_link_libraries(bench_rdp PRIVATE solidvnc_rdp_test_support)
target_include_directories(bench_tls PRIVATE ${PROJECT_SOURCE_DIR}/src/tls)
target_link_libraries(bench_tls PRIVATE solidvnc_mbedtls)
target_link_libraries(bench_ica PRIVATE solidvnc_ica_test_support)
target_link_libraries(bench_files PRIVATE solidvnc::files)
target_link_libraries(bench_record PRIVATE solidvnc::record)
target_link_libraries(bench_print PRIVATE solidvnc::print)
target_include_directories(bench_p2p PRIVATE ${PROJECT_SOURCE_DIR}/src/p2p)
target_link_libraries(bench_p2p PRIVATE solidvnc::p2p)
target_include_directories(bench_video PRIVATE ${PROJECT_SOURCE_DIR}/src/video)

# This program does not use solidvnc_base, which replaces malloc() on old systems.
add_executable(bench_heap bench_heap.cpp)
target_link_libraries(bench_heap PRIVATE solidvnc_heap)
solidvnc_options(bench_heap)
