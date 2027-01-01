# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
foreach(tool vncprobe vncdemo)
  add_executable(${tool} ${tool}.cpp)
  target_link_libraries(${tool} PRIVATE solidvnc::rfb)
  solidvnc_options(${tool})
endforeach()

add_executable(icaprobe icaprobe.cpp)
target_link_libraries(icaprobe PRIVATE solidvnc::ica)
solidvnc_options(icaprobe)
