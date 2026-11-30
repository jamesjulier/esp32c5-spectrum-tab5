cmake_minimum_required(VERSION 3.16)
# The vendored MooncakeUI component lives in components/mooncake-ui (found automatically).
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(esp32c5-spectrum-tab5)

idf_component_get_property(mcui_lib mooncake-ui COMPONENT_LIB)
target_compile_options(${mcui_lib} PRIVATE -std=gnu++20 -O2)
