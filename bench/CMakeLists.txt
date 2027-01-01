# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
foreach(name bench_decoders bench_encoders bench_files bench_ica bench_print bench_rdp bench_record
    bench_tls)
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
