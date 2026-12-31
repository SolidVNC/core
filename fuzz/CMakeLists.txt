# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
add_executable(fuzz_session fuzz_session.cpp)
target_link_libraries(fuzz_session PRIVATE solidvnc::rfb)
target_link_options(fuzz_session PRIVATE -fsanitize=fuzzer)
solidvnc_options(fuzz_session)

# Makes the first inputs for the fuzzer.
add_executable(make_corpus make_corpus.cpp)
target_link_libraries(make_corpus PRIVATE solidvnc_test_support)
solidvnc_options(make_corpus)
