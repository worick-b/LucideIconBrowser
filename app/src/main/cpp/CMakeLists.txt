cmake_minimum_required(VERSION 3.22.1)
project(lucidebrowser LANGUAGES C CXX)

add_library(
    lucidebrowser
    SHARED
    main.cpp
    nanovg.c
)

target_compile_features(lucidebrowser PRIVATE cxx_std_17)
set_target_properties(
    lucidebrowser
    PROPERTIES
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
        C_VISIBILITY_PRESET hidden
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
)

target_include_directories(
    lucidebrowser
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_compile_options(
    lucidebrowser
    PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra -Wno-unused-function -Wno-attributes -Wno-cast-function-type -Wno-ignored-qualifiers>
        $<$<CONFIG:Release>:-Os -flto=thin -ffunction-sections -fdata-sections -fno-math-errno -fno-trapping-math>
)

target_link_options(
    lucidebrowser
    PRIVATE
        -Wl,-z,max-page-size=16384
        $<$<CONFIG:Release>:-flto=thin -Wl,--gc-sections -Wl,--strip-all>
)

find_library(log-lib log REQUIRED)
find_library(android-lib android REQUIRED)
find_library(gles3-lib GLESv3 REQUIRED)
find_library(egl-lib EGL REQUIRED)

target_link_libraries(
    lucidebrowser
    PRIVATE
        ${log-lib}
        ${android-lib}
        ${gles3-lib}
        ${egl-lib}
)
