cmake_minimum_required(VERSION 3.28)
project(noktus_nimbus LANGUAGES CXX)

add_library(noktus INTERFACE)
target_include_directories(noktus INTERFACE include)
target_compile_features(noktus INTERFACE cxx_std_23)

find_package(Vulkan REQUIRED)
find_program(GLSLANG_VALIDATOR NAMES glslangValidator REQUIRED)

set(NOKTUS_SHADER_DIR ${CMAKE_CURRENT_BINARY_DIR}/noktus_shaders)
file(MAKE_DIRECTORY ${NOKTUS_SHADER_DIR})
set(NOKTUS_SHADERS)
foreach(shader draw2d.vert draw2d.frag mesh.vert)
    string(REPLACE "." "_" symbol ${shader})
    add_custom_command(
        OUTPUT ${NOKTUS_SHADER_DIR}/${symbol}.h
        COMMAND ${GLSLANG_VALIDATOR} -V --target-env vulkan1.3 --quiet --vn k_${symbol} -o ${NOKTUS_SHADER_DIR}/${symbol}.h
                ${CMAKE_CURRENT_SOURCE_DIR}/src/vulkan/shaders/${shader}
        DEPENDS src/vulkan/shaders/${shader})
    list(APPEND NOKTUS_SHADERS ${NOKTUS_SHADER_DIR}/${symbol}.h)
endforeach()

add_library(noktus_vulkan STATIC src/vulkan/renderer.cpp ${NOKTUS_SHADERS})
target_include_directories(noktus_vulkan PRIVATE ${NOKTUS_SHADER_DIR})
target_link_libraries(noktus_vulkan PUBLIC noktus PRIVATE Vulkan::Vulkan)

if(PROJECT_IS_TOP_LEVEL)
    add_executable(noktus_interface_compiles tests/interface_compiles.cpp)
    target_link_libraries(noktus_interface_compiles PRIVATE noktus)

    find_package(SDL3 REQUIRED)
    add_executable(noktus_window_clears tests/window_clears.cpp)
    target_link_libraries(noktus_window_clears PRIVATE noktus_vulkan SDL3::SDL3 Vulkan::Vulkan)
endif()
