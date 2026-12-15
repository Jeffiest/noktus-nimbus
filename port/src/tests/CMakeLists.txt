# darkcloud_tests links the whole port and game so a test can exercise a
# unit against the real game types. Each *_test.cpp holds
# GoogleTest cases; ctest runs one process per case, since the game's state is
# global.
include(FetchContent)
FetchContent_Declare(googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.18.0
    GIT_SHALLOW TRUE
    FIND_PACKAGE_ARGS NAMES GTest)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)
include(GoogleTest)

file(GLOB_RECURSE TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*_test.cpp)
add_executable(darkcloud_tests ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp ${TEST_SOURCES})
set_target_properties(darkcloud_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
target_include_directories(darkcloud_tests PRIVATE ${CMAKE_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/tools/dcdata)
dc_link_game(darkcloud_tests)
# The game's own screens are read from the copy beside it.
add_dependencies(darkcloud_tests dc_gameplay)
kz_port_tests(darkcloud_tests)
# Kazarov's own renderer and audio tests: neither is built.
get_target_property(darkcloud_test_sources darkcloud_tests SOURCES)
list(FILTER darkcloud_test_sources EXCLUDE REGEX "/kazarov/src/cpp/tests/(gfx|audio)_[a-z0-9_]+_test\\.cpp$")
set_target_properties(darkcloud_tests PROPERTIES SOURCES "${darkcloud_test_sources}")
target_link_libraries(darkcloud_tests PRIVATE GTest::gtest nlohmann_json::nlohmann_json)
# The converter is built with its own copy of nlohmann/json (third_party), which the game's may not be: a system's is taken where there is one
# (Ubuntu's is 3.11). A test handing the converter's functions its documents takes the converter's copy, or the two don't link: any test
# including gltf_builder.hpp, model_clips.hpp, model_motion.hpp, model_scripts.hpp, texture_plan.hpp or vertex_occlusion.hpp belongs in this list.
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/convert_models_test.cpp ${CMAKE_CURRENT_SOURCE_DIR}/surface_detail_test.cpp PROPERTIES INCLUDE_DIRECTORIES
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../third_party)

# A test that stalls is cut off; graphics startup can take several seconds on some systems. The clock
# cases measure short sleeps, which the parallel gfx cases skew, so they run on their own.
set(DC_TEST_TIMEOUT 30 CACHE STRING "Seconds a test case may run before it is cut off")
# The cases that need a Vulkan device have the gpu label, so a machine without one runs ctest -LE gpu. They are
# every suite in a test file that includes gfx_fixture.hpp or tex_fixture.hpp, found here so that a new one is labeled without a
# list to keep. Some start several renderers, each compiling every pipeline (seconds apiece, more on a software
# driver such as lavapipe), so they have their own limit.
set(DC_GPU_TEST_TIMEOUT 120 CACHE STRING "Seconds a test case that needs a Vulkan device may run")
set(device_suites)
foreach(source IN LISTS TEST_SOURCES)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${source})
    file(STRINGS ${source} fixture REGEX "^#include \"(gfx|tex)_fixture\\.hpp\"")
    if(fixture)
        file(STRINGS ${source} cases REGEX "^TEST(_F|_P)?\\([A-Za-z0-9_]+,")
        list(TRANSFORM cases REPLACE "^TEST(_F|_P)?\\(([A-Za-z0-9_]+),.*" "\\2")
        list(APPEND device_suites ${cases})
    endif()
endforeach()
list(REMOVE_DUPLICATES device_suites)
list(TRANSFORM device_suites APPEND ".*")
list(JOIN device_suites ":" device_filter)
set(device_filter "*GfxGpu*.*:${device_filter}")
# Cases that write tens of thousands of files: seconds on Linux, but on Windows each file's creation and deletion is
# slow enough (more so under an antivirus) that they outrun the default limit.
set(DC_SLOW_TEST_TIMEOUT 300 CACHE STRING "Seconds a case that writes many files may run")
set(slow_filter "DataArchive.PacksAndReadsPastClassicEntryLimit")
gtest_discover_tests(darkcloud_tests
    DISCOVERY_MODE PRE_TEST
    TEST_FILTER -PlatformClock.*:${device_filter}:${slow_filter}
    PROPERTIES TIMEOUT ${DC_TEST_TIMEOUT} ENVIRONMENT "DC_TEST_FONT=${CMAKE_SOURCE_DIR}/tools/font/ChronicleSharp-Bold.ttf")
gtest_discover_tests(darkcloud_tests
    DISCOVERY_MODE PRE_TEST
    TEST_FILTER ${device_filter}
    PROPERTIES TIMEOUT ${DC_GPU_TEST_TIMEOUT} LABELS gpu
        ENVIRONMENT "DC_TEST_FONT=${CMAKE_SOURCE_DIR}/tools/font/ChronicleSharp-Bold.ttf")
gtest_discover_tests(darkcloud_tests
    DISCOVERY_MODE PRE_TEST
    TEST_FILTER PlatformClock.*
    PROPERTIES TIMEOUT ${DC_TEST_TIMEOUT} ENVIRONMENT "DC_TEST_FONT=${CMAKE_SOURCE_DIR}/tools/font/ChronicleSharp-Bold.ttf" RUN_SERIAL TRUE)
gtest_discover_tests(darkcloud_tests
    DISCOVERY_MODE PRE_TEST
    TEST_FILTER ${slow_filter}
    PROPERTIES TIMEOUT ${DC_SLOW_TEST_TIMEOUT} ENVIRONMENT "DC_TEST_FONT=${CMAKE_SOURCE_DIR}/tools/font/ChronicleSharp-Bold.ttf")
