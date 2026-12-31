# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
foreach(tool vncprobe vncdemo)
  add_executable(${tool} ${tool}.cpp)
  target_link_libraries(${tool} PRIVATE solidvnc::rfb)
  solidvnc_options(${tool})
endforeach()
