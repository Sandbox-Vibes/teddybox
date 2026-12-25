cmake_minimum_required(VERSION 3.16)

set(EXTRA_COMPONENT_DIRS "components")
# only what main needs (and what that needs), not every ESP-IDF component
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

project(teddybox)
