# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Find FreeRDP 3. Linux and macOS have a package. For Windows, or for a program
# that must not need the package, set SOLIDVNC_FREERDP_ROOT to the result of
# third_party/freerdp/build.sh.
set(SOLIDVNC_FREERDP_ROOT "" CACHE PATH "The directory of FreeRDP, if it is not in the system")
if(SOLIDVNC_FREERDP_ROOT)
  list(PREPEND CMAKE_PREFIX_PATH "${SOLIDVNC_FREERDP_ROOT}")
  # A toolchain file can limit the search to this list.
  list(PREPEND CMAKE_FIND_ROOT_PATH "${SOLIDVNC_FREERDP_ROOT}")
  set(OPENSSL_USE_STATIC_LIBS ON)
endif()
find_package(WinPR 3 REQUIRED CONFIG)
find_package(FreeRDP 3 REQUIRED CONFIG)
find_package(FreeRDP-Client 3 REQUIRED CONFIG)
add_library(solidvnc_freerdp INTERFACE)
target_link_libraries(solidvnc_freerdp INTERFACE freerdp-client freerdp winpr)
if(WIN32 AND SOLIDVNC_FREERDP_ROOT)
  # The libraries are static. Without these names, the header files of
  # FreeRDP ask for a DLL.
  target_compile_definitions(solidvnc_freerdp INTERFACE FREERDP_EXPORTS WINPR_EXPORTS)
endif()
