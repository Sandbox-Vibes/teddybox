cmake_minimum_required(VERSION 3.16)

# ESP-ADF needs jsmn, nghttp and zlib from the Espressif component registry.
# Normally the component manager fetches them; without access to the
# registry put them into a folder and set IDF_EXTRA_COMPONENTS (and
# IDF_COMPONENT_MANAGER=0), see setup_libs.sh.
set(EXTRA_COMPONENT_DIRS "components")
if(DEFINED ENV{IDF_EXTRA_COMPONENTS})
    list(APPEND EXTRA_COMPONENT_DIRS "$ENV{IDF_EXTRA_COMPONENTS}")
endif()
# only what main needs (and what that needs), not every ADF component
set(COMPONENTS main)
include($ENV{ADF_PATH}/CMakeLists.txt)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# cJSON recurses for every [ or {: with its limit of 1000 a reply of nothing
# but brackets overflowed the stack of the task that parses it (4 to 8 KB)
idf_build_set_property(COMPILE_DEFINITIONS "-DCJSON_NESTING_LIMIT=16" APPEND)

project(teddybox)
