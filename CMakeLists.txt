cmake_minimum_required(VERSION 3.16)

# Board selection (one reference board since the unification: the
# Waveshare ESP32-C6-Touch-AMOLED-2.06): idf.py -DKALIBER_BOARD=waveshare_c6_amoled build
if(NOT DEFINED KALIBER_BOARD)
    set(KALIBER_BOARD "waveshare_c6_amoled")
endif()
message(STATUS "Kaliber board: ${KALIBER_BOARD}")

# Merge board sdkconfig on top of project defaults
set(SDKCONFIG_DEFAULTS
    "sdkconfig.defaults;components/board_hal/boards/${KALIBER_BOARD}/sdkconfig.defaults")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(kaliber)
