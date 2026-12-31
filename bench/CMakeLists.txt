# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
add_executable(bench_decoders bench_decoders.cpp)
target_link_libraries(bench_decoders PRIVATE solidvnc_test_support)
solidvnc_options(bench_decoders)
