# SPDX-FileCopyrightText: 2026 Boumedine Billal
# SPDX-FileCopyrightText: 2026 Jason Mejane
# SPDX-License-Identifier: Apache-2.0
# The 8 golden clips through the live path on an M5Stamp P4.
cmake_minimum_required(VERSION 3.22)
set(REPO ${CMAKE_CURRENT_LIST_DIR}/../..)
set(EXTRA_COMPONENT_DIRS ${REPO}/pieasr ${REPO}/components)
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(golden_clips)
