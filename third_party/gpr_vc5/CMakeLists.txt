cmake_minimum_required(VERSION 3.15)
project(gpr_vc5 LANGUAGES C)

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

file(GLOB VC5_COMMON_SRC "vc5_common/*.c")
file(GLOB VC5_DECODER_SRC "vc5_decoder/*.c")
file(GLOB COMMON_SRC "common/*.c" "common/private/*.c")

add_library(vc5_decoder STATIC
    ${VC5_COMMON_SRC}
    ${VC5_DECODER_SRC}
    ${COMMON_SRC}
)

target_include_directories(vc5_decoder PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/common
    ${CMAKE_CURRENT_SOURCE_DIR}/common/public
    ${CMAKE_CURRENT_SOURCE_DIR}/common/private
    ${CMAKE_CURRENT_SOURCE_DIR}/vc5_common
    ${CMAKE_CURRENT_SOURCE_DIR}/vc5_decoder
)

if(MSVC)
    target_compile_definitions(vc5_decoder PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
