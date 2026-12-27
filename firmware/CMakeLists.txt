cmake_minimum_required(VERSION 3.16)

# Firmware version shown in the web page and in the Pinscope dashboard.
set(PROJECT_VER "0.4.7")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(pinscope_bridge)
