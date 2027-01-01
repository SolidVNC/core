# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial

# Add one test program for one library.
#
# Parameters:
#   name     The name of the program.
#   library  The library of the protocol.
#   ARGN     More source files.
function(solidvnc_tool name library)
  add_executable(${name} ${name}.cpp ${ARGN})
  target_link_libraries(${name} PRIVATE solidvnc::${library})
  solidvnc_options(${name})
endfunction()

solidvnc_tool(vncdemo rfb)
solidvnc_tool(vncprobe rfb probe.cpp)
solidvnc_tool(icaprobe ica probe.cpp)
solidvnc_tool(nativeprobe rdp_native probe.cpp)
if(SOLIDVNC_RDP)
  solidvnc_tool(rdpprobe rdp probe.cpp)
endif()
solidvnc_tool(p2pprobe p2p)
