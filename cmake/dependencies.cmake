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
endif()
