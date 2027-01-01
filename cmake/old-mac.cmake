# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# A CMake toolchain file for the Macs before macOS 11. It adds the sysroots and
# the linkers of these systems to clang-retro.cmake. docs/building.md tells how
# to use it. The core and the client have the same file.
#
# Parameters (cache variables or environment variables):
#   CLANG_RETRO_TARGET   One of these:
#                          m68k-apple-macos           System 7 to Mac OS 8.1
#                          powerpc-apple-macos9       System 7.1.2 to Mac OS 9
#                          powerpc-apple-macosx10.4   Mac OS X 10.4 and 10.5
#                          i386-apple-macosx10.4      Mac OS X 10.4 to 10.14
#   SOLIDVNC_CCTOOLS     The directory with the linker ld64 for Mac OS X.
#                        cmake/build-cctools.sh makes it.

list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES SOLIDVNC_CCTOOLS)
if(NOT DEFINED SOLIDVNC_CCTOOLS AND DEFINED ENV{SOLIDVNC_CCTOOLS})
  set(SOLIDVNC_CCTOOLS "$ENV{SOLIDVNC_CCTOOLS}")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/clang-retro.cmake")
set(_mac_sysroots "${CLANG_RETRO_ROOT}/sysroots")

if(CLANG_RETRO_TRIPLE MATCHES "-apple-macosx10\\.4$")
  set(CLANG_RETRO_SYSROOT "${_mac_sysroots}/macosx10.4" CACHE INTERNAL "")
  set(_mac_sdk "${CLANG_RETRO_SYSROOT}/MacOSX10.4.sdk")
  set(_mac_flags "-isysroot ${_mac_sdk}")
  # Mac OS X 10.4 has no thread-local variables.
  string(APPEND _mac_flags " -femulated-tls")
  # This directory has the C++ headers in include/c++/v1. The releases of
  # clang-retro before 2027 have them out of the SDK.
  set(_mac_cxx "${_mac_sdk}/usr")
  if(NOT EXISTS "${_mac_cxx}/include/c++/v1")
    set(_mac_cxx "${CLANG_RETRO_SYSROOT}")
  endif()
  set(SOLIDVNC_MAC_CXX "${_mac_cxx}" CACHE INTERNAL "")
  set(_mac_cxx_flags "-nostdinc++ -isystem ${_mac_cxx}/include/c++/v1")
  set(_mac_tool "${SOLIDVNC_CCTOOLS}/bin/powerpc-apple-darwin8-")
  # ld64 cannot read the symbol tables of llvm-ar.
  foreach(tool AR RANLIB STRIP LIPO INSTALL_NAME_TOOL OTOOL)
    string(TOLOWER "${tool}" _mac_name)
    set(CMAKE_${tool} "${_mac_tool}${_mac_name}" CACHE FILEPATH "" FORCE)
  endforeach()
  if(CLANG_RETRO_TRIPLE MATCHES "^powerpc")
    set(_mac_builtins ppc_osx)
  else()
    set(_mac_builtins osx)
  endif()
  set(CMAKE_EXE_LINKER_FLAGS_INIT "-fuse-ld=${_mac_tool}ld -nostdlib++ -L${CLANG_RETRO_SYSROOT}/lib")
  set(CMAKE_CXX_STANDARD_LIBRARIES "-lc++ -lc++abi -lunwind \
${CLANG_RETRO_SYSROOT}/lib/darwin/libclang_rt.${_mac_builtins}.a" CACHE STRING "")
  set(CMAKE_FIND_ROOT_PATH "${_mac_sdk}")
  # The target gives the version and the processor. CMake must add no flags for them.
  set(CMAKE_OSX_SYSROOT "" CACHE STRING "")
elseif(CLANG_RETRO_TRIPLE MATCHES "-apple-macos9?$")
  set(CLANG_RETRO_SYSROOT "${_mac_sysroots}/macos-classic" CACHE INTERNAL "")
  set(SOLIDVNC_MACOS_CLASSIC ON)
  set(_mac_lib "${CLANG_RETRO_SYSROOT}/lib")
  set(_mac_flags "-D_GNU_SOURCE -ffunction-sections -fdata-sections \
-isystem ${_mac_lib}/include -isystem ${CLANG_RETRO_SYSROOT}/include")
  if(CLANG_RETRO_TRIPLE MATCHES "^m68k")
    # A Mac with a 68000 processor does not have sufficient memory for SolidVNC.
    string(APPEND _mac_flags " -mcpu=68020 -mcmodel=large")
  endif()
  set(_mac_cxx_flags "-nostdinc++ -isystem ${_mac_lib}/include/c++/v1/${CLANG_RETRO_TRIPLE} \
-isystem ${_mac_lib}/include/c++/v1")
  set(CMAKE_FIND_ROOT_PATH "${CLANG_RETRO_SYSROOT}")
  set(CMAKE_EXECUTABLE_SUFFIX .bin)
  # The programs of mac-sdk make a MacBinary file from the object files.
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  foreach(lang C CXX)
    set(CMAKE_EXECUTABLE_SUFFIX_${lang} .bin)
    set(CMAKE_${lang}_LINK_EXECUTABLE "${CMAKE_COMMAND} -E env CLANG=${_cr_bin}/clang \
${Python3_EXECUTABLE} ${CMAKE_CURRENT_LIST_DIR}/link-classic.py --sysroot ${CLANG_RETRO_SYSROOT} \
--target ${CLANG_RETRO_TRIPLE} -o <TARGET> <LINK_FLAGS> <OBJECTS> <LINK_LIBRARIES>")
  endforeach()
else()
  message(FATAL_ERROR "old-mac.cmake: the target ${CLANG_RETRO_TARGET} is not known.")
endif()

# The headers of the C library must come after those of the C++ library.
string(APPEND CMAKE_CXX_FLAGS_INIT " ${_mac_cxx_flags}")
foreach(lang C CXX ASM)
  string(APPEND CMAKE_${lang}_FLAGS_INIT " ${_mac_flags}")
endforeach()
