# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial

# Set the compiler options that all of our targets use.
#
# Parameters:
#   target  The name of the target.
function(solidvnc_options target)
  target_compile_features(${target} PUBLIC cxx_std_20)
  set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8
      $<$<BOOL:${SOLIDVNC_WERROR}>:/WX>)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wshadow
      $<$<BOOL:${SOLIDVNC_WERROR}>:-Werror>)
  endif()
  if(WIN32)
    target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN
      _WINSOCK_DEPRECATED_NO_WARNINGS _CRT_SECURE_NO_WARNINGS)
  endif()
endfunction()

# Add one library of the core, with the alias solidvnc::NAME.
#
# Parameters:
#   name  The name, for example "rfb".
#   ARGN  The source files.
function(solidvnc_library name)
  add_library(solidvnc_${name} STATIC ${ARGN})
  add_library(solidvnc::${name} ALIAS solidvnc_${name})
  target_include_directories(solidvnc_${name} PUBLIC ${PROJECT_SOURCE_DIR}/include)
  solidvnc_options(solidvnc_${name})
endfunction()
