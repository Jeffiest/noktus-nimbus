cmake_minimum_required(VERSION 3.28)
project(noktus_nimbus LANGUAGES CXX)

add_library(noktus INTERFACE)
target_include_directories(noktus INTERFACE include)
target_compile_features(noktus INTERFACE cxx_std_23)

if(PROJECT_IS_TOP_LEVEL)
    add_executable(noktus_interface_compiles tests/interface_compiles.cpp)
    target_link_libraries(noktus_interface_compiles PRIVATE noktus)
endif()
