cmake_minimum_required(VERSION 3.22.1)
project("lucidebrowser")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(
    lucidebrowser
    SHARED
    main.cpp
    nanovg.c
)

target_include_directories(
    lucidebrowser
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
)

find_library(log-lib log)
find_library(android-lib android)
find_library(GLESv3-lib GLESv3)
find_library(EGL-lib EGL)

target_link_libraries(
    lucidebrowser
    ${log-lib}
    ${android-lib}
    ${GLESv3-lib}
    ${EGL-lib}
)
