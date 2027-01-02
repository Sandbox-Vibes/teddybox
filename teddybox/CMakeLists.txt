cmake_minimum_required(VERSION 3.16)

set(EXTRA_COMPONENT_DIRS "components")
# only what main needs (and what that needs), not every ESP-IDF component
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# cJSON recurses for every [ or {: with its limit of 1000 a reply of nothing
# but brackets overflowed the stack of the task that parses it (4 to 8 KB)
# (ESP-IDF 6: cJSON is a component of its own, CONFIG_CJSON_NESTING_LIMIT)
if(IDF_VERSION_MAJOR LESS 6)
    idf_build_set_property(COMPILE_DEFINITIONS "-DCJSON_NESTING_LIMIT=16" APPEND)
endif()

project(teddybox)
