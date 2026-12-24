cmake_minimum_required(VERSION 3.16)

# The version lives in main/nod_api.h. In the finished file it is what the phone
# app shows before installing it.
file(STRINGS main/nod_api.h version REGEX "NOD_FIRMWARE_VERSION")
string(REGEX REPLACE ".*\"(.*)\".*" "\\1" PROJECT_VER "${version}")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(nod_gadget)
