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
target_include_directories(fuzz_session PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
solidvnc_fuzz(fuzz_server rfb)
solidvnc_fuzz(fuzz_peer rfb)
target_include_directories(fuzz_peer PRIVATE ${PROJECT_SOURCE_DIR}/src/rfb)
solidvnc_fuzz(fuzz_sign_in rfb)
target_include_directories(fuzz_sign_in PRIVATE ${PROJECT_SOURCE_DIR}/src/rfb)
solidvnc_fuzz(fuzz_open_id sso)
solidvnc_fuzz(fuzz_ica ica)
solidvnc_fuzz(fuzz_rdp rdp_native)
target_link_libraries(fuzz_rdp PRIVATE solidvnc_rdp_test_support)
solidvnc_fuzz(fuzz_record record)
target_link_libraries(fuzz_record PRIVATE solidvnc_test_support)

solidvnc_fuzz(fuzz_p2p p2p)
target_include_directories(fuzz_p2p PRIVATE ${PROJECT_SOURCE_DIR}/src/p2p)

solidvnc_fuzz(fuzz_print print)
target_include_directories(fuzz_print PRIVATE ${PROJECT_SOURCE_DIR}/src/rfb)

# Makes the first inputs for the fuzz tests.
add_executable(make_corpus make_corpus.cpp)
target_link_libraries(make_corpus PRIVATE solidvnc_test_support solidvnc_ica_test_support
  solidvnc_rdp_test_support solidvnc::p2p solidvnc::print solidvnc::record)
target_include_directories(make_corpus PRIVATE ${PROJECT_SOURCE_DIR}/src/p2p
  ${PROJECT_SOURCE_DIR}/src/rfb)
solidvnc_options(make_corpus)
