# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
add_executable(vncprobe vncprobe.cpp)
target_link_libraries(vncprobe PRIVATE solidvnc::rfb)
solidvnc_options(vncprobe)
