cmake_minimum_required(VERSION 3.16)
# No downloaded components: only our own sources and ESP-IDF.
set(ENV{IDF_COMPONENT_MANAGER} "0")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# Build only what "main" needs: Wi-Fi and Bluetooth stay out.
idf_build_set_property(MINIMAL_BUILD ON)
project(parrot)
