# SPDX-FileCopyrightText: 2026 Boumedine Billal
# SPDX-FileCopyrightText: 2026 Jason Mejane
# SPDX-License-Identifier: Apache-2.0
set(REPO ${CMAKE_CURRENT_LIST_DIR}/../../..)
idf_component_register(SRCS "app_main.cpp"
                       INCLUDE_DIRS "."
                       EMBED_FILES "${REPO}/pieasr/tests/data/1272-128104-0000.wav" "${REPO}/pieasr/tests/data/1272-128104-0001.wav" "${REPO}/pieasr/tests/data/1272-128104-0003.wav" "${REPO}/pieasr/tests/data/1272-128104-0005.wav" "${REPO}/pieasr/tests/data/1272-128104-0006.wav" "${REPO}/pieasr/tests/data/1272-128104-0007.wav" "${REPO}/pieasr/tests/data/1272-128104-0008.wav" "${REPO}/pieasr/tests/data/1272-128104-0010.wav" 
                       PRIV_REQUIRES asr_service p4sdcard esp_timer heap)
