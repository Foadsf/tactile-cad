cmake_minimum_required(VERSION 3.22.1)
project(tactile_cad_jni LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(TCAD_CORE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../../core")

add_library(tactile_cad_jni SHARED
    tcad_jni.cpp
    "${TCAD_CORE_DIR}/src/c_api.cpp"
)

target_include_directories(tactile_cad_jni PRIVATE
    "${TCAD_CORE_DIR}/include"
)

target_compile_options(tactile_cad_jni PRIVATE -O2 -Wall)
find_library(log-lib log)
target_link_libraries(tactile_cad_jni PRIVATE ${log-lib})
