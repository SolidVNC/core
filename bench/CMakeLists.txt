# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
foreach(name bench_decoders bench_encoders bench_ica bench_tls)
  add_executable(${name} ${name}.cpp)
  target_link_libraries(${name} PRIVATE solidvnc_test_support)
  solidvnc_options(${name})
endforeach()
target_include_directories(bench_tls PRIVATE ${PROJECT_SOURCE_DIR}/src/tls)
target_link_libraries(bench_tls PRIVATE solidvnc_mbedtls)
target_link_libraries(bench_ica PRIVATE solidvnc_ica_test_support)
