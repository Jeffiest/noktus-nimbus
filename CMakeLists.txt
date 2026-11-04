cmake_minimum_required(VERSION 3.28)
project(noktus_nimbus LANGUAGES CXX)

add_library(noktus INTERFACE)
target_include_directories(noktus INTERFACE include)
target_compile_features(noktus INTERFACE cxx_std_23)

find_package(Vulkan REQUIRED)
add_library(noktus_vulkan STATIC src/vulkan/renderer.cpp)
target_link_libraries(noktus_vulkan PUBLIC noktus PRIVATE Vulkan::Vulkan)

if(PROJECT_IS_TOP_LEVEL)
    add_executable(noktus_interface_compiles tests/interface_compiles.cpp)
    target_link_libraries(noktus_interface_compiles PRIVATE noktus)

    find_package(SDL3 REQUIRED)
    add_executable(noktus_window_clears tests/window_clears.cpp)
    target_link_libraries(noktus_window_clears PRIVATE noktus_vulkan SDL3::SDL3 Vulkan::Vulkan)
endif()
