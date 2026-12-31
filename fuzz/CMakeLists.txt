# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
foreach(name fuzz_session fuzz_server)
  add_executable(${name} ${name}.cpp)
  target_link_libraries(${name} PRIVATE solidvnc::rfb)
  target_link_options(${name} PRIVATE -fsanitize=fuzzer)
  solidvnc_options(${name})
endforeach()

# Makes the first inputs for the two fuzz tests.
add_executable(make_corpus make_corpus.cpp)
target_link_libraries(make_corpus PRIVATE solidvnc_test_support)
solidvnc_options(make_corpus)
