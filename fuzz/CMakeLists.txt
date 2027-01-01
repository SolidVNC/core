# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial

# Add one fuzz test.
#
# Parameters:
#   name     The name of the program.
#   library  The library that it tests.
function(solidvnc_fuzz name library)
  add_executable(${name} ${name}.cpp)
  target_link_libraries(${name} PRIVATE solidvnc::${library})
  target_link_options(${name} PRIVATE -fsanitize=fuzzer)
  solidvnc_options(${name})
endfunction()

solidvnc_fuzz(fuzz_session rfb)
solidvnc_fuzz(fuzz_server rfb)
solidvnc_fuzz(fuzz_peer rfb)
target_include_directories(fuzz_peer PRIVATE ${PROJECT_SOURCE_DIR}/src/rfb)
solidvnc_fuzz(fuzz_ica ica)

# Makes the first inputs for the fuzz tests.
add_executable(make_corpus make_corpus.cpp)
target_link_libraries(make_corpus PRIVATE solidvnc_test_support solidvnc_ica_test_support)
solidvnc_options(make_corpus)
