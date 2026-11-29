# The x64 port: the game's code built with clang as C++26 for the host.
#
# port/src/game and port/include/game are the port's own copy of the game's
# code, forked from ps2/src and ps2/include; the rest of port/src is the
# platform layer it runs on. ps2/ is the matching decompilation alone and the
# port does not compile it.

if(NOT CMAKE_CXX_COMPILER)
    set(CMAKE_CXX_COMPILER clang++)
endif()
enable_language(CXX)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# darkcloud is position-independent (DC_LINK_OPTIONS below).
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

set(KZ_ROOT "${KAZAROV_SOURCE_DIR}")
if(NOT EXISTS ${KZ_ROOT}/include/kazarov/port.h)
    message(FATAL_ERROR "${KZ_ROOT} is empty: run git submodule update --init tools/kazarov")
endif()

# Archives Kazarov's FetchContent_Declare downloads take their extraction time, so a changed URL
# rebuilds what they hold. Set before the include: its functions keep the policies they were defined under.
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
include(${KZ_ROOT}/cmake/KazarovPort.cmake)

# Python runs the port override script from the Kazarov submodule.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
# Flatpak builds have no network: their single-file libraries are staged in audio_decoders/ and stb_truetype/; others fetch them.
set(KZ_PORT_VENDOR_DIRS ${CMAKE_SOURCE_DIR}/audio_decoders ${CMAKE_SOURCE_DIR}/stb_truetype)
# The Flatpak also stages each library Kazarov's FetchContent_Declare downloads, in flatpak-deps/<name>
# (scripts/port/flatpak_sources.py checks the manifest), and FetchContent takes it from there. Other
# builds have no flatpak-deps/ and download them as declared.
file(GLOB staged_dependencies LIST_DIRECTORIES true "${CMAKE_SOURCE_DIR}/flatpak-deps/*")
foreach(staged IN LISTS staged_dependencies)
    if(IS_DIRECTORY "${staged}")
        get_filename_component(dependency "${staged}" NAME)
        string(TOUPPER "${dependency}" dependency_upper)
        set(FETCHCONTENT_SOURCE_DIR_${dependency_upper} "${staged}")
    endif()
endforeach()
# After the staged copies are named: it fetches as it's included.
include(${CMAKE_SOURCE_DIR}/cmake/ChronicleFormats.cmake)
kz_port_host_library(dc_host)
get_target_property(dc_host_sources dc_host SOURCES)
# Noktus draws the game (Noktus's step 13) and plays its sound (port/src/sound, the owner, 2026-11-21): Kazarov's renderer, its shaders, and its
# audio's mixer and output aren't built. port/src/render/gfx_host.cpp answers the gfx calls game code and Kazarov's platform code still make.
list(FILTER dc_host_sources EXCLUDE REGEX "/audio/[a-z_]+\\.cpp$|/platform/audio\\.cpp$")
list(FILTER dc_host_sources EXCLUDE REGEX "/gfx/(displaylist|draw|memory|pipelines|readback|renderer|requirements|resources|thread|vulkan_android)\\.cpp$|\\.spv\\.hpp$")
set_property(TARGET dc_host PROPERTY SOURCES ${dc_host_sources})
# The stb single-file libraries Kazarov's glyph and TrueType code includes define more than that code calls: their unused functions are the
# libraries', not something to answer for here, and they were the from-scratch build's only warnings bar one.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    set_source_files_properties(${KAZAROV_SOURCE_DIR}/src/cpp/platform/glyphs.cpp ${KAZAROV_SOURCE_DIR}/src/cpp/platform/ttffont.cpp
                                PROPERTIES COMPILE_OPTIONS -Wno-unused-function)
endif()
# Called from static constructors, so a global that needs constructing here would be used before it was: see G() in the file.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    set_source_files_properties(src/render/gfx_host.cpp PROPERTIES COMPILE_OPTIONS "-Werror=global-constructors")
endif()

set(GAME_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src/game)
set(PORT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src)
file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS ${GAME_DIR}/*.cpp)
file(GLOB_RECURSE PORT_SOURCES CONFIGURE_DEPENDS ${PORT_DIR}/*.cpp)
list(FILTER PORT_SOURCES EXCLUDE REGEX "/tests/|^${GAME_DIR}/")
set(PORT_DEFINITIONS PORT PAL)

# What both halves are compiled with. The game was written for MWCC, which
# accepts constructs clang rejects by default: pointers truncated to 32-bit
# integers, narrowing in braced initialisers and the register keyword.
add_library(dc_options INTERFACE)
target_compile_definitions(dc_options INTERFACE ${PORT_DEFINITIONS})
target_include_directories(dc_options INTERFACE
    ${CMAKE_SOURCE_DIR}/port/include ${KZ_ROOT}/include ${CMAKE_SOURCE_DIR}/port/include/game ${CMAKE_SOURCE_DIR}/port/include/game/sce)
target_compile_options(dc_options INTERFACE
    "SHELL:-include \"${CMAKE_SOURCE_DIR}/port/include/port.h\""
    -fms-extensions -ffunction-sections -fdata-sections -Wno-register)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(dc_options INTERFACE -fpermissive -Wno-narrowing -fno-aggressive-loop-optimizations)
else()
    target_compile_options(dc_options INTERFACE -Wno-c++11-narrowing -Wno-return-mismatch)
endif()
# arm64 clang fuses a*b+c into one rounding by default; x86-64 has no FMA in its
# baseline. Off everywhere so the game's arithmetic rounds the same on both.
target_compile_options(dc_options INTERFACE -ffp-contract=off)

if(WIN32 AND (NOT MINGW OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang"))
    message(FATAL_ERROR "The Windows build requires clang/llvm-mingw")
endif()

# The game units may include the platform layer's headers (port/src and the generated headers), so
# dc_ps2 gets dc_port's include path and libraries; dc_port_includes below adds the include path.
add_library(dc_ps2 OBJECT ${GAME_SOURCES})
target_link_libraries(dc_ps2 PRIVATE dc_options SDL3::SDL3 Vulkan::Vulkan nlohmann_json::nlohmann_json kz_port_headers)
# Retail's code reads locals it never set and falls off the end of functions
# that return a value, and ps2/src keeps both because the match depends on
# them. MWCC gave each a defined if arbitrary result; these flags give the port
# a defined one too, along with the type punning and wraparound the code assumes.
target_compile_options(dc_ps2 PRIVATE -ftrivial-auto-var-init=zero -fno-strict-aliasing -fwrapv)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(dc_ps2 PRIVATE -Werror=return-type)
else()
    target_compile_options(dc_ps2 PRIVATE -fno-strict-return)
endif()
# What is left on warns about behaviour the port may still need to answer for:
# uninitialised reads, missing returns, format strings, overlapping copies and
# the like. What is turned off describes how MWCC-era source is spelled -- string
# literals as char *, MWCC's pragmas, 32-bit pointer casts, the unused names
# and expressions matching leaves behind -- which ps2/src cannot change without
# changing what MWCC compiles.
target_compile_options(dc_ps2 PRIVATE -Wall -Wno-writable-strings -Wno-unknown-pragmas
    -Wno-mismatched-tags -Wno-missing-braces -Wno-char-subscripts -Wno-overloaded-virtual
    -Wno-pointer-to-int-cast -Wno-int-to-pointer-cast -Wno-int-to-void-pointer-cast
    -Wno-void-pointer-to-int-cast -Wno-unused-variable -Wno-unused-but-set-variable
    -Wno-unused-local-typedef -Wno-unused-label -Wno-unused-function -Wno-unused-value
    -Wno-unused-const-variable -Wno-undefined-internal -Wno-self-assign -Wno-deprecated-volatile)

set(PORT_LIB_SOURCES ${PORT_SOURCES})
list(FILTER PORT_LIB_SOURCES EXCLUDE REGEX "/tests/|/main\\.cpp$")

set(SHADER_HEADER_DIR ${CMAKE_BINARY_DIR}/generated)


# port/icon/chronicle-128.rgba, the window icon's raw 128x128 RGBA pixels, as a byte array.
set(ICON_RGBA ${CMAKE_SOURCE_DIR}/port/icon/chronicle-128.rgba)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${ICON_RGBA})
file(READ ${ICON_RGBA} icon_hex HEX)
string(REGEX REPLACE "(..)" "0x\\1," icon_bytes "${icon_hex}")
file(CONFIGURE OUTPUT ${SHADER_HEADER_DIR}/icon/chronicle.hpp
    CONTENT "#pragma once\n#include <cstdint>\ninline constexpr int kIconSize = 128;\ninline constexpr std::uint8_t kIconRgba[] = {${icon_bytes}};\n")

# CREDITS, one contributor a line and # for comments, as the About page's list of names.
set(CREDITS_FILE ${CMAKE_SOURCE_DIR}/CREDITS)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CREDITS_FILE})
file(STRINGS ${CREDITS_FILE} credit_lines ENCODING UTF-8)
set(credit_names "")
foreach(line IN LISTS credit_lines)
    string(STRIP "${line}" line)
    if(line STREQUAL "" OR line MATCHES "^#")
        continue()
    endif()
    string(REPLACE "\\" "\\\\" line "${line}")
    string(REPLACE "\"" "\\\"" line "${line}")
    string(APPEND credit_names "\"${line}\", ")
endforeach()
if(credit_names STREQUAL "")
    set(credit_names "\"\"")
endif()
file(CONFIGURE OUTPUT ${SHADER_HEADER_DIR}/options/credits.hpp
    CONTENT "#pragma once\ninline constexpr const char *kCredits[] = {${credit_names}};\n")

kz_port_sce_sources(DC_SCE_SOURCES LIBS libvu0 libpad libmc sifdev sifrpc eekernel libcdvd libgraph libdma libpkt)
add_subdirectory(${NOKTUS_SOURCE_DIR} ${CMAKE_BINARY_DIR}/noktus)
# Noktus's launcher sets the game up, looks after its datapacks and starts it: beside the game, which it finds there.
if(TARGET noktus_launcher)
    set_target_properties(noktus_launcher PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
endif()
# Noktus's credits beside the game: they hold the licences of what it and the launcher carry (Kazarov's, the libraries'), which go with every copy.
configure_file(${NOKTUS_SOURCE_DIR}/CREDITS.md ${CMAKE_BINARY_DIR}/CREDITS.md COPYONLY)
add_library(dc_port OBJECT ${PORT_LIB_SOURCES} ${DC_SCE_SOURCES})
# The release's version (Noktus's NOKTUS_RELEASE_VERSION, which a release build sets), for the game's log and the title screen; empty in a
# developer's build. On the one file that reads it, so a new version rebuilds only that.
set_source_files_properties(${PORT_DIR}/app/version.cpp PROPERTIES COMPILE_DEFINITIONS "DC_RELEASE_VERSION=\"${NOKTUS_RELEASE_VERSION}\"")
target_link_libraries(dc_port PRIVATE dc_options SDL3::SDL3 Vulkan::Vulkan nlohmann_json::nlohmann_json fastgltf::fastgltf kz_port_headers chronicle_zstd noktus_convert)
# port/src, the generated headers, the header-only disc readers in tools/dcdata and the stb directories: captionfont.cpp
# rasterizes with stb_truetype and platform/png_image.cpp decodes with stb_image, which Kazarov stages
# (or fetches) for dc_host.
function(dc_port_includes target)
    target_include_directories(${target} PRIVATE ${NOKTUS_SOURCE_DIR}/include ${PORT_DIR} ${SHADER_HEADER_DIR} ${CMAKE_SOURCE_DIR}/tools/dcdata)
    get_target_property(dc_host_includes dc_host INCLUDE_DIRECTORIES)
    foreach(include_dir IN LISTS dc_host_includes)
        if(EXISTS ${include_dir}/stb_truetype.h OR EXISTS ${include_dir}/stb_image.h)
            target_include_directories(${target} PRIVATE ${include_dir})
        endif()
    endforeach()
endfunction()
dc_port_includes(dc_port)
dc_port_includes(dc_ps2)
# The game's headers trip a few warnings that only describe how MWCC's source
# was written, not a problem in the port.
target_compile_options(dc_port PRIVATE -Wall -Wno-mismatched-tags -Wno-unused-label
    -Wno-overloaded-virtual -Wno-unused-function)

# Shared by the game and its tests: the port's objects, the game's and the link
# flags they need. The executable is position-independent on every platform:
# the game's casts of pointers to 32-bit integers are all widened in port/src
# (docs/port/truncations.md), so nothing has to sit below 4 GiB.
# Names the PS2 build gives through ps2/config/*/object_fixups.json are
# ordinary definitions in the game units (EditGaijiTbl in
# port/src/game/clsmes.cpp). GetItem in port/src/game/dngstatusdata.cpp reads WeaponList directly rather than
# through ItemPutListTbl12_bytes.
if(WIN32)
    set(DC_LINK_OPTIONS -fuse-ld=lld -Wl,--gc-sections -Wl,--error-limit=0)
elseif(APPLE)
    set(DC_LINK_OPTIONS -Wl,-dead_strip)
else()
    set(DC_LINK_OPTIONS -fuse-ld=lld -Wl,--gc-sections -Wl,--error-limit=0 -pie -Wl,-z,separate-code)
endif()

function(dc_link_game target)
    target_sources(${target} PRIVATE $<TARGET_OBJECTS:dc_port> $<TARGET_OBJECTS:dc_ps2>)
    target_link_libraries(${target} PRIVATE noktus_vulkan noktus_audio dc_options dc_host kz_port_headers SDL3::SDL3 Vulkan::Vulkan fastgltf::fastgltf nlohmann_json::nlohmann_json
        chronicle_zstd noktus_convert)
    target_include_directories(${target} PRIVATE ${PORT_DIR} ${CMAKE_SOURCE_DIR}/tools/dcdata)
    target_compile_options(${target} PRIVATE -Wall -Wno-mismatched-tags -Wno-unused-label
        -Wno-overloaded-virtual -Wno-unused-function)
    target_link_options(${target} PRIVATE ${DC_LINK_OPTIONS})
endfunction()

add_executable(darkcloud ${PORT_DIR}/main.cpp)
set_target_properties(darkcloud PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
dc_link_game(darkcloud)
if(WIN32)
    target_link_options(darkcloud PRIVATE -municode)
    enable_language(RC)
    target_sources(darkcloud PRIVATE ${CMAKE_SOURCE_DIR}/port/icon/chronicle.rc)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # A Linux release carries SDL3 beside the game (tools/release.sh), since most systems don't have it: the game looks in its own folder,
    # however it's started, from the launcher or by hand.
    # Linked with it as built, not CMake's build-tree run path, whose padding leaves an empty entry: the current folder, from which a planted
    # library would load.
    set_target_properties(darkcloud PROPERTIES BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH "\$ORIGIN")
endif()

include(GNUInstallDirs)
install(TARGETS darkcloud RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(TARGET noktus_launcher)
    install(TARGETS noktus_launcher RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()
install(FILES ${CMAKE_BINARY_DIR}/CREDITS.md DESTINATION ${CMAKE_INSTALL_BINDIR})

# The strings the port draws itself, translated (docs/LOCALIZATION.md): lang/ beside the executable, where the
# game reads its language files.
add_custom_target(dc_lang
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/lang $<TARGET_FILE_DIR:darkcloud>/lang
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/tools/font/ChronicleSharp-Bold.ttf
            $<TARGET_FILE_DIR:darkcloud>/lang/font.ttf
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/tools/font/ChronicleSharp-Regular.ttf
            $<TARGET_FILE_DIR:darkcloud>/lang/font_thin.ttf
    COMMENT "Copying the port's translated strings and text fonts")
add_dependencies(darkcloud dc_lang)
install(DIRECTORY lang/ DESTINATION ${CMAKE_INSTALL_BINDIR}/lang)

# The title font beside the game too, for the launcher's header to name the game in (it's also built into the game), with its licence.
add_custom_target(dc_launcher_fonts
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:darkcloud>/assets/fonts
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/tools/font/ChronicleTitle-Bold.ttf ${CMAKE_SOURCE_DIR}/tools/font/ChronicleTitle-OFL.txt
            $<TARGET_FILE_DIR:darkcloud>/assets/fonts/
    COMMENT "Copying the launcher's title font")
add_dependencies(darkcloud dc_launcher_fonts)
install(FILES ${CMAKE_SOURCE_DIR}/tools/font/ChronicleTitle-Bold.ttf ${CMAKE_SOURCE_DIR}/tools/font/ChronicleTitle-OFL.txt
        DESTINATION ${CMAKE_INSTALL_BINDIR}/assets/fonts)
install(FILES ${CMAKE_SOURCE_DIR}/tools/font/ChronicleSharp-Bold.ttf DESTINATION ${CMAKE_INSTALL_BINDIR}/lang RENAME font.ttf)
install(FILES ${CMAKE_SOURCE_DIR}/tools/font/ChronicleSharp-Regular.ttf DESTINATION ${CMAKE_INSTALL_BINDIR}/lang RENAME font_thin.ttf)

# The button symbols (docs/GLYPHS.md): glyphs/ beside the executable. Rebuilt from art by tools/glyphs/build_glyphs.py.
add_custom_target(dc_glyphs
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/glyphs $<TARGET_FILE_DIR:darkcloud>/glyphs
    COMMENT "Copying the button symbols")
add_dependencies(darkcloud dc_glyphs)
install(DIRECTORY glyphs/ DESTINATION ${CMAKE_INSTALL_BINDIR}/glyphs)

# The packs the game ships (port/datapacks/README.md): assets/datapacks beside the executable, with the list of
# those on until a player chooses in datapacks/datapacks.json (Quality of Life; Enhanced fishing is off). The
# packages carry assets/ already.
add_custom_target(dc_datapacks
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/datapacks/enhanced_fishing
            $<TARGET_FILE_DIR:darkcloud>/assets/datapacks/enhanced_fishing
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/datapacks/qol
            $<TARGET_FILE_DIR:darkcloud>/assets/datapacks/qol
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/datapacks/datapacks.json
            $<TARGET_FILE_DIR:darkcloud>/assets/datapacks/datapacks.json
    COMMENT "Copying the packs the game ships")
add_dependencies(darkcloud dc_datapacks)
install(DIRECTORY datapacks/enhanced_fishing datapacks/qol DESTINATION ${CMAKE_INSTALL_BINDIR}/assets/datapacks)
install(FILES datapacks/datapacks.json DESTINATION ${CMAKE_INSTALL_BINDIR}/assets/datapacks)

# The gameplay documents (docs/ITEM_FRAMEWORK.md): assets/gameplay beside the executable, which the launcher's setup puts in the data, where
# the game reads them and packs override them.
add_custom_target(dc_gameplay
    COMMAND ${CMAKE_COMMAND} -E rm -rf $<TARGET_FILE_DIR:darkcloud>/assets/gameplay
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/gameplay $<TARGET_FILE_DIR:darkcloud>/assets/gameplay
    COMMENT "Copying the gameplay documents")
add_dependencies(darkcloud dc_gameplay)
install(DIRECTORY gameplay/ DESTINATION ${CMAKE_INSTALL_BINDIR}/assets/gameplay)

# The tests use an installed GoogleTest, or fetch one at configure time; a build with neither turns them off.
option(DC_BUILD_TESTS "Build darkcloud_tests" ON)
if(DC_BUILD_TESTS)
    enable_testing()
    add_subdirectory(src/tests)
endif()
