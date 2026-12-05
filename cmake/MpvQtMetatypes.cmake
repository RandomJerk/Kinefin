# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Patch step of the mpvqt 1.2.1 fetch: makes the metatypes extraction of src/CMakeLists.txt (-DFILE=) independent of the ECM version, and does nothing if it already is
file(READ "${FILE}" content)
string(REPLACE "VERSION_GREATER_EQUAL \"6.27\"" "VERSION_GREATER_EQUAL \"6.0\"" patched "${content}")
if(NOT patched STREQUAL content)
    file(WRITE "${FILE}" "${patched}")
endif()
