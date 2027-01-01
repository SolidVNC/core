# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Each dependency has a fixed commit, thus all builds use the same source.
# docs/dependencies.md gives the licenses.
if(DEFINED ENV{FETCHCONTENT_BASE_DIR})
  # CI keeps this directory for the next run.
  set(FETCHCONTENT_BASE_DIR "$ENV{FETCHCONTENT_BASE_DIR}" CACHE PATH "The dependencies")
endif()
include(FetchContent)

if(SOLIDVNC_SYSTEM_ZLIB)
  find_package(ZLIB REQUIRED)
  add_library(solidvnc_zlib INTERFACE)
  target_link_libraries(solidvnc_zlib INTERFACE ZLIB::ZLIB)
else()
  # SOURCE_SUBDIR has no CMakeLists.txt, thus the build files of zlib do
  # not run. They make system checks that old systems do not support.
  FetchContent_Declare(zlib
    GIT_REPOSITORY https://github.com/madler/zlib.git
    GIT_TAG 99623ef7097352da7993ba614161fd6a311e046e # v1.4
    SOURCE_SUBDIR solidvnc-not-used
    EXCLUDE_FROM_ALL)
  FetchContent_MakeAvailable(zlib)
  add_library(solidvnc_zlib STATIC)
  foreach(file adler32 compress crc32 deflate inffast inflate inftrees trees zutil)
    target_sources(solidvnc_zlib PRIVATE ${zlib_SOURCE_DIR}/${file}.c)
  endforeach()
  target_include_directories(solidvnc_zlib SYSTEM PUBLIC ${zlib_SOURCE_DIR})
endif()

# The build files of zstd make more libraries than we need.
FetchContent_Declare(zstd
  GIT_REPOSITORY https://github.com/facebook/zstd.git
  GIT_TAG f8745da6ff1ad1e7bab384bd1f9d742439278e99 # v1.5.7
  SOURCE_SUBDIR solidvnc-not-used
  EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(zstd)
file(GLOB zstd_files ${zstd_SOURCE_DIR}/lib/common/*.c ${zstd_SOURCE_DIR}/lib/compress/*.c
  ${zstd_SOURCE_DIR}/lib/decompress/*.c)
add_library(solidvnc_zstd STATIC ${zstd_files})
target_include_directories(solidvnc_zstd SYSTEM PUBLIC ${zstd_SOURCE_DIR}/lib)
target_compile_definitions(solidvnc_zstd PRIVATE ZSTD_DISABLE_ASM=1 ZSTD_LEGACY_SUPPORT=0)
if(CMAKE_SIZEOF_VOID_P EQUAL 4 AND NOT MSVC)
  target_compile_options(solidvnc_zstd PRIVATE
    "SHELL:-include \"${CMAKE_CURRENT_LIST_DIR}/zstd_cpu.h\"")
endif()

# The fixed-point code of Opus does not need a floating-point unit, and it has
# the same speed as the other code on new processors.
FetchContent_Declare(opus
  GIT_REPOSITORY https://github.com/xiph/opus.git
  GIT_TAG 22244de5a79bd1d6d623c32e72bf1954b56235be # v1.6.1
  SOURCE_SUBDIR solidvnc-not-used
  EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(opus)
file(GLOB opus_files ${opus_SOURCE_DIR}/celt/*.c ${opus_SOURCE_DIR}/silk/*.c
  ${opus_SOURCE_DIR}/silk/fixed/*.c)
list(FILTER opus_files EXCLUDE REGEX "_demo\\.c$")
foreach(file extensions opus opus_decoder opus_encoder repacketizer)
  list(APPEND opus_files ${opus_SOURCE_DIR}/src/${file}.c)
endforeach()
add_library(solidvnc_opus STATIC ${opus_files})
target_include_directories(solidvnc_opus SYSTEM PUBLIC ${opus_SOURCE_DIR}/include
  PRIVATE ${opus_SOURCE_DIR} ${opus_SOURCE_DIR}/celt ${opus_SOURCE_DIR}/silk
  ${opus_SOURCE_DIR}/silk/fixed)
target_compile_definitions(solidvnc_opus PRIVATE OPUS_BUILD FIXED_POINT DISABLE_FLOAT_API
  $<IF:$<BOOL:${MSVC}>,USE_ALLOCA,VAR_ARRAYS>)
if(NOT MSVC)
  target_compile_options(solidvnc_opus PRIVATE -w)
endif()

include(${CMAKE_CURRENT_LIST_DIR}/mbedtls.cmake)

if(SOLIDVNC_TESTS)
  FetchContent_Declare(doctest
    GIT_REPOSITORY https://github.com/doctest/doctest.git
    GIT_TAG 2d0a9359a60c51affe2a9bebb1be1dca47868151 # v2.5.3
    SOURCE_SUBDIR solidvnc-not-used
    EXCLUDE_FROM_ALL)
  FetchContent_MakeAvailable(doctest)
  add_library(solidvnc_doctest INTERFACE)
  target_include_directories(solidvnc_doctest SYSTEM INTERFACE ${doctest_SOURCE_DIR})
  if(solidvnc_classic_mac)
    target_compile_definitions(solidvnc_doctest INTERFACE DOCTEST_CONFIG_NO_POSIX_SIGNALS)
  endif()
endif()
