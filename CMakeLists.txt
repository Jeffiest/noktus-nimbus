cmake_minimum_required(VERSION 3.28)

# NOKTUS_GAME builds the game (port/, docs/PC.md) with everything below; off, the renderer, audio, converter and launcher alone, with
# their own tests.
option(NOKTUS_GAME "Build the game (port/) as well as the renderer, audio, converter and launcher" ON)
# The game is clang's C++26, so a build with it takes clang unless told another compiler.
if(NOKTUS_GAME AND NOT CMAKE_CXX_COMPILER AND NOT DEFINED ENV{CXX})
    set(CMAKE_CXX_COMPILER clang++)
endif()
project(noktus_nimbus LANGUAGES C CXX)

# No C++ modules here. Without this, CMake 3.28 and later scan every C++20 source for them, and newer CMake also
# builds `import std` with each target's flags: the game's forced port.h then fails that build without its includes.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

include(GNUInstallDirs)
enable_testing()

# This build's release version ("1.2.0", or "v1.2.0" as tagged), which a release build sets: the launcher's updates compare it with GitHub's
# latest release, and the game shows it on the title screen. Empty, a developer's build.
set(NOKTUS_RELEASE_VERSION "" CACHE STRING "This build's release version, for the launcher's updates; empty for a developer's build")

if(NOKTUS_GAME)
    # Allows local builds against another Kazarov checkout.
    set(KAZAROV_SOURCE_DIR "${CMAKE_SOURCE_DIR}/tools/kazarov" CACHE PATH "Kazarov source tree")
    get_filename_component(KAZAROV_SOURCE_DIR "${KAZAROV_SOURCE_DIR}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
    # Everything the game links is built as it is: C++26, position-independent (darkcloud is a PIE).
    set(CMAKE_CXX_STANDARD 26)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
    set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    # nlohmann/json at the version third_party/nlohmann holds, which the converter is built with: the game and the converter pass json between
    # them (convert/pack_motion.hpp), so both need the same one. An installed copy only if it is that version (Ubuntu's 3.11.3 isn't), else
    # the release is fetched. Declared before the port, whose Kazarov would take any installed version.
    include(FetchContent)
    FetchContent_Declare(nlohmann_json
        URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
        URL_HASH SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa
        FIND_PACKAGE_ARGS 3.12.0 EXACT CONFIG)
    FetchContent_MakeAvailable(nlohmann_json)
    # First, so the converter below takes its chronicle_zstd.
    add_subdirectory(port)
endif()

add_library(noktus INTERFACE)
target_include_directories(noktus INTERFACE include)
target_compile_features(noktus INTERFACE cxx_std_23)

find_package(Vulkan REQUIRED)
find_program(GLSLANG_VALIDATOR NAMES glslangValidator REQUIRED)

set(NOKTUS_SHADER_DIR ${CMAKE_CURRENT_BINARY_DIR}/noktus_shaders)
file(MAKE_DIRECTORY ${NOKTUS_SHADER_DIR})
set(NOKTUS_SHADERS)
foreach(shader draw2d.vert draw2d.frag mesh.vert output.vert output.frag interface.frag motion_view.frag taa_resolve.frag taa_sharpen.frag fsr_keep.frag
               smaa_edges.frag smaa_weights.frag smaa_blend.frag finish.comp cluster.comp sky_cube.comp skin.comp mips.comp grass.comp trail.comp ground_map.vert ground_map.frag shadow.vert shadow.frag shadow_fog.frag depth_copy.frag heat.frag focus_down.frag focus_blur.frag focus_lay.frag haze.frag
               bloom_down.frag bloom_up.frag glow.frag fire.frag occlusion.frag occlusion_blur.frag)
    string(REPLACE "." "_" symbol ${shader})
    add_custom_command(
        OUTPUT ${NOKTUS_SHADER_DIR}/${symbol}.h
        COMMAND ${GLSLANG_VALIDATOR} -V --target-env vulkan1.3 --quiet -I${CMAKE_CURRENT_SOURCE_DIR}/third_party/smaa --vn k_${symbol}
                -o ${NOKTUS_SHADER_DIR}/${symbol}.h ${CMAKE_CURRENT_SOURCE_DIR}/src/vulkan/shaders/${shader}
        DEPENDS src/vulkan/shaders/${shader} src/vulkan/shaders/smaa_settings.glsl src/vulkan/shaders/colour.glsl src/vulkan/shaders/focus.glsl src/vulkan/shaders/bloom.glsl
                src/vulkan/shaders/object.glsl src/vulkan/shaders/sway.glsl src/vulkan/shaders/lights.glsl src/vulkan/shaders/path.glsl third_party/smaa/SMAA.hlsl)
    list(APPEND NOKTUS_SHADERS ${NOKTUS_SHADER_DIR}/${symbol}.h)
endforeach()
# The same shaders writing motion as well, for drawing on the screen when motion is asked for.
foreach(shader draw2d.vert draw2d.frag mesh.vert interface.frag)
    string(REPLACE "." "_" symbol ${shader})
    add_custom_command(
        OUTPUT ${NOKTUS_SHADER_DIR}/${symbol}_motion.h
        COMMAND ${GLSLANG_VALIDATOR} -V --target-env vulkan1.3 --quiet -DMOTION --vn k_${symbol}_motion -o ${NOKTUS_SHADER_DIR}/${symbol}_motion.h
                ${CMAKE_CURRENT_SOURCE_DIR}/src/vulkan/shaders/${shader}
        DEPENDS src/vulkan/shaders/${shader} src/vulkan/shaders/colour.glsl src/vulkan/shaders/object.glsl src/vulkan/shaders/sway.glsl src/vulkan/shaders/lights.glsl)
    list(APPEND NOKTUS_SHADERS ${NOKTUS_SHADER_DIR}/${symbol}_motion.h)
endforeach()
# Meshes' vertex shader building ground grass's thin blades from their records (PULLED), with and without motion.
foreach(variant mesh_vert_pulled mesh_vert_pulled_motion)
    set(defines -DPULLED)
    if(variant STREQUAL "mesh_vert_pulled_motion")
        list(APPEND defines -DMOTION)
    endif()
    add_custom_command(
        OUTPUT ${NOKTUS_SHADER_DIR}/${variant}.h
        COMMAND ${GLSLANG_VALIDATOR} -V --target-env vulkan1.3 --quiet ${defines} --vn k_${variant} -o ${NOKTUS_SHADER_DIR}/${variant}.h
                ${CMAKE_CURRENT_SOURCE_DIR}/src/vulkan/shaders/mesh.vert
        DEPENDS src/vulkan/shaders/mesh.vert src/vulkan/shaders/colour.glsl src/vulkan/shaders/object.glsl src/vulkan/shaders/sway.glsl src/vulkan/shaders/lights.glsl)
    list(APPEND NOKTUS_SHADERS ${NOKTUS_SHADER_DIR}/${variant}.h)
endforeach()
# The shadow's fragment shader writing ambient occlusion's mask of characters as well.
add_custom_command(
    OUTPUT ${NOKTUS_SHADER_DIR}/shadow_frag_mask.h
    COMMAND ${GLSLANG_VALIDATOR} -V --target-env vulkan1.3 --quiet -DMASK --vn k_shadow_frag_mask -o ${NOKTUS_SHADER_DIR}/shadow_frag_mask.h
            ${CMAKE_CURRENT_SOURCE_DIR}/src/vulkan/shaders/shadow.frag
    DEPENDS src/vulkan/shaders/shadow.frag)
list(APPEND NOKTUS_SHADERS ${NOKTUS_SHADER_DIR}/shadow_frag_mask.h)
# The shadow's vertex shader cutting a caster at its height (MeshDraw::cast_height), where clip distances are offered.
add_custom_command(
    OUTPUT ${NOKTUS_SHADER_DIR}/shadow_vert_cut.h
    COMMAND ${GLSLANG_VALIDATOR} -V --target-env vulkan1.3 --quiet -DCUT --vn k_shadow_vert_cut -o ${NOKTUS_SHADER_DIR}/shadow_vert_cut.h
            ${CMAKE_CURRENT_SOURCE_DIR}/src/vulkan/shaders/shadow.vert
    DEPENDS src/vulkan/shaders/shadow.vert src/vulkan/shaders/sway.glsl)
list(APPEND NOKTUS_SHADERS ${NOKTUS_SHADER_DIR}/shadow_vert_cut.h)
# Meshes' own fragment shader, with and without motion: draw2d.frag lighting each pixel of a lit mesh.
# And foliage's depth pre-pass: its alpha test alone (DEPTH_ONLY), then its colour tested against that depth before it's lit (EARLY).
foreach(variant mesh_frag mesh_frag_motion mesh_frag_refract mesh_frag_project mesh_frag_depth mesh_frag_early mesh_frag_early_motion)
    set(defines -DMESH)
    if(variant STREQUAL "mesh_frag_motion")
        list(APPEND defines -DMOTION)
    elseif(variant STREQUAL "mesh_frag_depth")
        list(APPEND defines -DDEPTH_ONLY)
    elseif(variant STREQUAL "mesh_frag_early")
        list(APPEND defines -DEARLY)
    elseif(variant STREQUAL "mesh_frag_early_motion")
        list(APPEND defines -DEARLY -DMOTION)
    elseif(variant STREQUAL "mesh_frag_refract")
        list(APPEND defines -DREFRACT)
    elseif(variant STREQUAL "mesh_frag_project")
        list(APPEND defines -DPROJECT)
    endif()
    add_custom_command(
        OUTPUT ${NOKTUS_SHADER_DIR}/${variant}.h
        COMMAND ${GLSLANG_VALIDATOR} -V --target-env vulkan1.3 --quiet ${defines} --vn k_${variant} -o ${NOKTUS_SHADER_DIR}/${variant}.h
                ${CMAKE_CURRENT_SOURCE_DIR}/src/vulkan/shaders/draw2d.frag
        DEPENDS src/vulkan/shaders/draw2d.frag src/vulkan/shaders/colour.glsl src/vulkan/shaders/object.glsl src/vulkan/shaders/sway.glsl src/vulkan/shaders/lights.glsl src/vulkan/shaders/path.glsl)
    list(APPEND NOKTUS_SHADERS ${NOKTUS_SHADER_DIR}/${variant}.h)
endforeach()

# AMD's FSR 3.1 upscaler's passes (third_party/fsr3, MIT), built as its SDK builds them for Vulkan, for a picture at its own size: motion at its
# size, unjittered, depth 1 nearest, sharpened after by RCAS; one set for the display's encoding and one for linear light (HDR).
set(FSR3_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fsr3)
file(GLOB FSR3_HEADERS ${FSR3_DIR}/gpu/*.h ${FSR3_DIR}/gpu/*/*.h)
foreach(pass prepare_inputs luma_pyramid shading_change_pyramid shading_change prepare_reactivity luma_instability accumulate rcas debug_view)
    foreach(light sdr hdr)
        if(light STREQUAL "hdr")
            set(hdr_input 1)
        else()
            set(hdr_input 0)
        endif()
        add_custom_command(
            OUTPUT ${NOKTUS_SHADER_DIR}/fsr_${pass}_${light}.h
            COMMAND ${GLSLANG_VALIDATOR} -V --target-env vulkan1.3 --quiet -S comp -I${FSR3_DIR}/gpu -I${FSR3_DIR}/gpu/fsr3upscaler
                    -DFFX_GPU=1 -DFFX_GLSL=1 -DFFX_HALF=0
                    -DFFX_FSR3UPSCALER_OPTION_UPSAMPLE_SAMPLERS_USE_DATA_HALF=0 -DFFX_FSR3UPSCALER_OPTION_ACCUMULATE_SAMPLERS_USE_DATA_HALF=0
                    -DFFX_FSR3UPSCALER_OPTION_REPROJECT_SAMPLERS_USE_DATA_HALF=1 -DFFX_FSR3UPSCALER_OPTION_POSTPROCESSLOCKSTATUS_SAMPLERS_USE_DATA_HALF=0
                    -DFFX_FSR3UPSCALER_OPTION_UPSAMPLE_USE_LANCZOS_TYPE=2 -DFFX_FSR3UPSCALER_OPTION_REPROJECT_USE_LANCZOS_TYPE=0
                    -DFFX_FSR3UPSCALER_OPTION_HDR_COLOR_INPUT=${hdr_input} -DFFX_FSR3UPSCALER_OPTION_LOW_RESOLUTION_MOTION_VECTORS=1
                    -DFFX_FSR3UPSCALER_OPTION_JITTERED_MOTION_VECTORS=0 -DFFX_FSR3UPSCALER_OPTION_INVERTED_DEPTH=1 -DFFX_FSR3UPSCALER_OPTION_APPLY_SHARPENING=1
                    --vn k_fsr_${pass}_${light} -o ${NOKTUS_SHADER_DIR}/fsr_${pass}_${light}.h ${FSR3_DIR}/shaders/ffx_fsr3upscaler_${pass}_pass.glsl
            DEPENDS ${FSR3_DIR}/shaders/ffx_fsr3upscaler_${pass}_pass.glsl ${FSR3_HEADERS})
        list(APPEND NOKTUS_SHADERS ${NOKTUS_SHADER_DIR}/fsr_${pass}_${light}.h)
    endforeach()
endforeach()

add_library(noktus_vulkan STATIC src/vulkan/renderer.cpp src/vulkan/gpu.cpp src/vulkan/fsr.cpp src/vulkan/vma.cpp src/vulkan/pipelines.cpp src/classes.cpp src/order.cpp src/steps.cpp src/placement.cpp src/motion.cpp src/pacing.cpp src/workers.cpp ${NOKTUS_SHADERS})
target_include_directories(noktus_vulkan PRIVATE src ${NOKTUS_SHADER_DIR} third_party/smaa)
# Its own warnings aren't ours to fix.
target_include_directories(noktus_vulkan SYSTEM PRIVATE third_party/vma)
set_source_files_properties(src/vulkan/vma.cpp PROPERTIES COMPILE_OPTIONS "-w")
target_link_libraries(noktus_vulkan PUBLIC noktus PRIVATE Vulkan::Vulkan)

# Audio: sounds as objects rendered onto the speakers there are (docs/AUDIO_PLAN.md), out through SDL. A host that builds SDL itself has its target
# already.
if(NOT TARGET SDL3::SDL3)
    find_package(SDL3 REQUIRED)
endif()
add_library(noktus_audio STATIC src/audio/engine.cpp src/audio/speakers.cpp src/audio/device.cpp src/audio/wav.cpp src/audio/spu.cpp src/audio/synth.cpp src/audio/sequence.cpp src/audio/reverb.cpp
    src/audio/decode.cpp)
target_include_directories(noktus_audio PRIVATE src)
# The decoders, third party: their own warnings aren't Noktus's to fix.
target_include_directories(noktus_audio SYSTEM PRIVATE third_party/dr_libs third_party/stb)
target_link_libraries(noktus_audio PUBLIC noktus PRIVATE SDL3::SDL3)

# The converter: the game's data from the player's own disc, stage by stage (docs/LAUNCHER_PLAN.md). The launcher links it; noktus-convert is its
# command line.
# The textures are packed with zstd 1.5.7, as the game reads them: the game's own (cmake/ChronicleFormats.cmake) when it is built, otherwise
# fetched at the same hash and built from its sources alone (its CMake installs whatever is asked).
if(TARGET chronicle_zstd)
    set(NOKTUS_ZSTD chronicle_zstd)
else()
    include(FetchContent)
    enable_language(C)
    FetchContent_Declare(noktus_zstd
        URL https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz
        URL_HASH SHA256=eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3
        SOURCE_SUBDIR sources-only)
    FetchContent_MakeAvailable(noktus_zstd)
    file(GLOB noktus_zstd_sources CONFIGURE_DEPENDS
        ${noktus_zstd_SOURCE_DIR}/lib/common/*.c ${noktus_zstd_SOURCE_DIR}/lib/compress/*.c ${noktus_zstd_SOURCE_DIR}/lib/decompress/*.c)
    add_library(noktus_zstd STATIC ${noktus_zstd_sources})
    target_include_directories(noktus_zstd SYSTEM PUBLIC ${noktus_zstd_SOURCE_DIR}/lib)
    target_compile_definitions(noktus_zstd PRIVATE ZSTD_DISABLE_ASM)
    set_target_properties(noktus_zstd PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
    set(NOKTUS_ZSTD noktus_zstd)
endif()

add_library(noktus_convert STATIC convert/disc.cpp convert/disc_search.cpp convert/index.cpp convert/containers.cpp convert/raw.cpp convert/gameplay.cpp
    convert/sound.cpp convert/sound_formats.cpp convert/sha256.cpp convert/ktx2.cpp convert/pictures.cpp convert/texture_names.cpp
    convert/textures.cpp convert/data_version.cpp convert/model_handles.cpp convert/models.cpp convert/model_records.cpp convert/model_scripts.cpp convert/model_math.cpp convert/model_motion.cpp
    convert/model_clips.cpp convert/gltf_builder.cpp convert/memory_card_icon.cpp convert/archive.cpp convert/png.cpp convert/surface_detail.cpp
    convert/vertex_occlusion.cpp convert/standard_motion.cpp convert/standard_motion_read.cpp convert/pack_motion.cpp convert/data_files.cpp convert/export_png.cpp convert/export_model.cpp)
target_compile_features(noktus_convert PUBLIC cxx_std_23)
# The model stage's arithmetic must round as the data's converter always did, which a fused multiply-add wouldn't.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(noktus_convert PRIVATE -ffp-contract=off)
endif()
target_include_directories(noktus_convert PUBLIC convert)
# A file built into a target as `extern const unsigned char <symbol>[]` and `<symbol>Size` in `namespace_`, so the program needs nothing beside
# it. Written only when the file changes, so a configure doesn't rebuild it.
function(noktus_embed target namespace_ symbol file)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${file})
    file(READ ${file} bytes HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${bytes}")
    file(RELATIVE_PATH shown ${CMAKE_CURRENT_SOURCE_DIR} ${file})
    set(made ${CMAKE_CURRENT_BINARY_DIR}/generated/${symbol}.cpp)
    file(WRITE ${made}.new
        "// Made by CMakeLists.txt from ${shown}.\n#include <cstddef>\nnamespace ${namespace_} {\n"
        "extern const unsigned char ${symbol}[] = {${bytes}};\n"
        "extern const std::size_t ${symbol}Size = sizeof(${symbol});\n}\n")
    configure_file(${made}.new ${made} COPYONLY)
    target_sources(${target} PRIVATE ${made})
endfunction()

# The motions' English names (third_party/kazarov, under Kazarov's MIT licence), which the model stage names the clips by.
noktus_embed(noktus_convert noktus::convert kMotionNamesTable ${CMAKE_CURRENT_SOURCE_DIR}/third_party/kazarov/motion_names.json)
target_include_directories(noktus_convert SYSTEM PRIVATE third_party)
# simdjson reads the standard motions back (convert/standard_motion_read.cpp): the game's copy when it is built, otherwise the same release
# fetched as the game's build fetches it (tools/kazarov/cmake/KazarovGltf.cmake).
if(NOT TARGET simdjson::simdjson)
    include(FetchContent)
    set(SIMDJSON_DEVELOPER_MODE OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(simdjson
        URL https://codeload.github.com/simdjson/simdjson/tar.gz/refs/tags/v4.6.11
        URL_HASH SHA256=61d948fc24f0d793829ad658058e7597d064988a89b4607ea02e401a82df98ff
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(simdjson)
endif()
target_link_libraries(noktus_convert PRIVATE ${NOKTUS_ZSTD} simdjson::simdjson)
add_executable(noktus_convert_tool convert/main.cpp)
set_target_properties(noktus_convert_tool PROPERTIES OUTPUT_NAME noktus-convert)
target_link_libraries(noktus_convert_tool PRIVATE noktus_convert)

# The launcher: sets the game up from the player's disc, looks after its datapacks and starts it (docs/LAUNCHER_PLAN.md). Dear ImGui drawn with SDL's
# own renderer, so it needs no Vulkan.
option(NOKTUS_LAUNCHER "Build the launcher" ON)
if(NOKTUS_LAUNCHER)
    add_library(noktus_imgui STATIC third_party/imgui/imgui.cpp third_party/imgui/imgui_draw.cpp third_party/imgui/imgui_tables.cpp
        third_party/imgui/imgui_widgets.cpp third_party/imgui/backends/imgui_impl_sdl3.cpp third_party/imgui/backends/imgui_impl_sdlrenderer3.cpp)
    target_include_directories(noktus_imgui SYSTEM PUBLIC third_party/imgui third_party/imgui/backends)
    target_compile_options(noktus_imgui PRIVATE -w) # its own warnings aren't Noktus's to fix
    target_link_libraries(noktus_imgui PUBLIC SDL3::SDL3)
    add_executable(noktus_launcher launcher/main.cpp launcher/look.cpp launcher/places.cpp launcher/packs.cpp launcher/setup.cpp launcher/disc_finder.cpp launcher/saves.cpp launcher/export.cpp launcher/focus.cpp)
    set_target_properties(noktus_launcher PROPERTIES OUTPUT_NAME noktus-launcher)
    target_compile_features(noktus_launcher PRIVATE cxx_std_23)
    target_include_directories(noktus_launcher SYSTEM PRIVATE third_party)
    target_link_libraries(noktus_launcher PRIVATE noktus noktus_convert noktus_imgui SDL3::SDL3)
    # Its typeface (third_party/source-sans, under the SIL Open Font License).
    noktus_embed(noktus_launcher noktus::launcher kSourceSansRegular ${CMAKE_CURRENT_SOURCE_DIR}/third_party/source-sans/SourceSans3-Regular.ttf)
    noktus_embed(noktus_launcher noktus::launcher kSourceSansSemibold ${CMAKE_CURRENT_SOURCE_DIR}/third_party/source-sans/SourceSans3-Semibold.ttf)
    if(WIN32)
        target_link_options(noktus_launcher PRIVATE -mwindows)
        target_link_libraries(noktus_launcher PRIVATE user32) # launcher/focus.cpp
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        # A Linux release carries SDL3 beside the launcher, since most systems don't have it: the launcher looks in its own folder.
        # Linked with it as built, not CMake's build-tree run path, whose padding leaves an empty entry: the current folder, from which a
        # planted library would load.
        set_target_properties(noktus_launcher PROPERTIES BUILD_WITH_INSTALL_RPATH ON INSTALL_RPATH "\$ORIGIN")
        # As RUNPATH, as the game's is, so a player's LD_LIBRARY_PATH comes first for both.
        target_link_options(noktus_launcher PRIVATE -Wl,--enable-new-dtags)
    endif()
    # Its updates (docs/LAUNCHER_PLAN.md, slice 9), compared with GitHub's latest release by NOKTUS_RELEASE_VERSION: a developer's build
    # never looks. Downloads go through WinHTTP on Windows; elsewhere through libcurl, opened at run time, so that the launcher needs it only
    # to update.
    target_sources(noktus_launcher PRIVATE launcher/http.cpp launcher/unzip.cpp launcher/update.cpp)
    set_source_files_properties(launcher/update.cpp PROPERTIES COMPILE_DEFINITIONS "NOKTUS_RELEASE_VERSION=\"${NOKTUS_RELEASE_VERSION}\"")
    if(WIN32)
        target_link_libraries(noktus_launcher PRIVATE winhttp)
    else()
        target_link_libraries(noktus_launcher PRIVATE ${CMAKE_DL_LIBS})
    endif()
endif()

# The launcher sets the game up, looks after its datapacks and starts it: beside the game, which it finds there.
if(NOKTUS_GAME AND TARGET noktus_launcher)
    set_target_properties(noktus_launcher PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
    install(TARGETS noktus_launcher RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

# The renderer's and audio's own tests, which need a GPU and a window: off by default beside the game, whose tests run anywhere.
if(NOKTUS_GAME)
    set(noktus_tests_default OFF)
else()
    set(noktus_tests_default ON)
endif()
option(NOKTUS_TESTS "Build the renderer's and audio's own tests" ${noktus_tests_default})
if(NOKTUS_TESTS)
    add_executable(noktus_interface_compiles tests/interface_compiles.cpp)
    target_link_libraries(noktus_interface_compiles PRIVATE noktus)

    add_executable(noktus_placement tests/placement.cpp src/placement.cpp)
    target_include_directories(noktus_placement PRIVATE src)
    target_link_libraries(noktus_placement PRIVATE noktus)
    add_test(NAME noktus_placement COMMAND noktus_placement)

    add_executable(noktus_window_clears tests/window_clears.cpp)
    target_link_libraries(noktus_window_clears PRIVATE noktus_vulkan SDL3::SDL3 Vulkan::Vulkan)
    add_test(NAME noktus_window_clears COMMAND noktus_window_clears)

    add_executable(noktus_output tests/output.cpp)
    target_include_directories(noktus_output PRIVATE src)
    target_include_directories(noktus_output SYSTEM PRIVATE third_party/vma)
    target_link_libraries(noktus_output PRIVATE noktus_vulkan SDL3::SDL3 Vulkan::Vulkan)
    add_test(NAME noktus_output COMMAND noktus_output)

    add_executable(noktus_scene_depth tests/scene_depth.cpp)
    target_link_libraries(noktus_scene_depth PRIVATE noktus_vulkan SDL3::SDL3 Vulkan::Vulkan)
    add_test(NAME noktus_scene_depth COMMAND noktus_scene_depth)

    add_executable(noktus_copies tests/copies.cpp)
    target_link_libraries(noktus_copies PRIVATE noktus_vulkan SDL3::SDL3 Vulkan::Vulkan)
    add_test(NAME noktus_copies COMMAND noktus_copies)

    add_executable(noktus_surfaces tests/surfaces.cpp)
    target_link_libraries(noktus_surfaces PRIVATE noktus_vulkan SDL3::SDL3 Vulkan::Vulkan)
    add_test(NAME noktus_surfaces COMMAND noktus_surfaces)

    add_executable(noktus_meshes tests/meshes.cpp)
    target_link_libraries(noktus_meshes PRIVATE noktus_vulkan SDL3::SDL3 Vulkan::Vulkan)
    add_test(NAME noktus_meshes COMMAND noktus_meshes)

    add_executable(noktus_motion_vectors tests/motion_vectors.cpp)
    target_link_libraries(noktus_motion_vectors PRIVATE noktus_vulkan SDL3::SDL3 Vulkan::Vulkan)
    add_test(NAME noktus_motion_vectors COMMAND noktus_motion_vectors)

    add_executable(noktus_anti_aliasing tests/anti_aliasing.cpp)
    target_link_libraries(noktus_anti_aliasing PRIVATE noktus_vulkan SDL3::SDL3 Vulkan::Vulkan)
    add_test(NAME noktus_anti_aliasing COMMAND noktus_anti_aliasing)

    add_executable(noktus_steps tests/steps.cpp src/steps.cpp src/classes.cpp)
    target_include_directories(noktus_steps PRIVATE src)
    target_link_libraries(noktus_steps PRIVATE noktus)
    add_test(NAME noktus_steps COMMAND noktus_steps)

    add_executable(noktus_order tests/order.cpp src/order.cpp src/classes.cpp)
    target_include_directories(noktus_order PRIVATE src)
    target_link_libraries(noktus_order PRIVATE noktus)
    add_test(NAME noktus_order COMMAND noktus_order)
    add_executable(noktus_classes tests/classes.cpp src/classes.cpp)
    target_include_directories(noktus_classes PRIVATE src)
    target_link_libraries(noktus_classes PRIVATE noktus)
    add_test(NAME noktus_classes COMMAND noktus_classes)
    add_executable(noktus_motion tests/motion.cpp src/motion.cpp)
    target_include_directories(noktus_motion PRIVATE src)
    target_link_libraries(noktus_motion PRIVATE noktus)
    add_test(NAME noktus_motion COMMAND noktus_motion)

    add_executable(noktus_pacing tests/pacing.cpp src/pacing.cpp)
    target_include_directories(noktus_pacing PRIVATE src)
    target_link_libraries(noktus_pacing PRIVATE noktus)
    add_test(NAME noktus_pacing COMMAND noktus_pacing)

    add_executable(noktus_workers tests/workers.cpp src/workers.cpp)
    target_include_directories(noktus_workers PRIVATE src)
    target_link_libraries(noktus_workers PRIVATE noktus)
    add_test(NAME noktus_workers COMMAND noktus_workers)

    add_executable(noktus_shared_frames tests/shared_frames.cpp)
    target_link_libraries(noktus_shared_frames PRIVATE noktus_vulkan SDL3::SDL3)
    add_test(NAME noktus_shared_frames COMMAND noktus_shared_frames)

    add_executable(noktus_window_shapes tests/window_shapes.cpp)
    target_link_libraries(noktus_window_shapes PRIVATE noktus_vulkan SDL3::SDL3)
    add_test(NAME noktus_window_shapes COMMAND noktus_window_shapes)

    add_executable(noktus_paced tests/paced.cpp)
    target_link_libraries(noktus_paced PRIVATE noktus_vulkan SDL3::SDL3)
    add_test(NAME noktus_paced COMMAND noktus_paced)

    add_executable(noktus_linear tests/linear.cpp)
    target_link_libraries(noktus_linear PRIVATE noktus_vulkan SDL3::SDL3)
    add_test(NAME noktus_linear COMMAND noktus_linear)
    add_executable(noktus_wind_gusts tests/wind_gusts.cpp)
    target_link_libraries(noktus_wind_gusts PRIVATE noktus_vulkan SDL3::SDL3)
    add_test(NAME noktus_wind_gusts COMMAND noktus_wind_gusts)

    add_executable(noktus_shadow_fog tests/shadow_fog.cpp)
    target_link_libraries(noktus_shadow_fog PRIVATE noktus_vulkan SDL3::SDL3)
    add_test(NAME noktus_shadow_fog COMMAND noktus_shadow_fog)

    add_executable(noktus_focus tests/focus.cpp)
    target_link_libraries(noktus_focus PRIVATE noktus_vulkan SDL3::SDL3)
    add_test(NAME noktus_focus COMMAND noktus_focus)
    add_executable(noktus_water tests/water.cpp)
    target_link_libraries(noktus_water PRIVATE noktus_vulkan SDL3::SDL3)
    add_test(NAME noktus_water COMMAND noktus_water)
    add_executable(noktus_heat tests/heat.cpp)
    target_link_libraries(noktus_heat PRIVATE noktus_vulkan SDL3::SDL3)
    add_test(NAME noktus_heat COMMAND noktus_heat)
    add_executable(noktus_fire tests/fire.cpp)
    target_link_libraries(noktus_fire PRIVATE noktus_vulkan SDL3::SDL3)
    add_test(NAME noktus_fire COMMAND noktus_fire)
    add_executable(noktus_bloom tests/bloom.cpp)
    target_link_libraries(noktus_bloom PRIVATE noktus_vulkan SDL3::SDL3)
    add_test(NAME noktus_bloom COMMAND noktus_bloom)
    add_executable(noktus_light tests/light.cpp)
    target_link_libraries(noktus_light PRIVATE noktus_vulkan SDL3::SDL3)
    add_test(NAME noktus_light COMMAND noktus_light)

    add_executable(noktus_audio_mix tests/audio_mix.cpp)
    target_link_libraries(noktus_audio_mix PRIVATE noktus_audio SDL3::SDL3)
    add_test(NAME noktus_audio_mix COMMAND noktus_audio_mix)
    add_executable(noktus_audio_voices tests/audio_voices.cpp)
    target_include_directories(noktus_audio_voices PRIVATE src)
    target_link_libraries(noktus_audio_voices PRIVATE noktus_audio SDL3::SDL3)
    add_test(NAME noktus_audio_voices COMMAND noktus_audio_voices)
    add_executable(noktus_audio_sequence tests/audio_sequence.cpp)
    target_link_libraries(noktus_audio_sequence PRIVATE noktus_audio SDL3::SDL3)
    add_test(NAME noktus_audio_sequence COMMAND noktus_audio_sequence)
    add_executable(noktus_audio_position tests/audio_position.cpp)
    target_link_libraries(noktus_audio_position PRIVATE noktus_audio SDL3::SDL3)
    add_test(NAME noktus_audio_position COMMAND noktus_audio_position)
    add_executable(noktus_audio_reverb tests/audio_reverb.cpp)
    target_include_directories(noktus_audio_reverb PRIVATE src)
    target_link_libraries(noktus_audio_reverb PRIVATE noktus_audio SDL3::SDL3)
    add_test(NAME noktus_audio_reverb COMMAND noktus_audio_reverb)
    add_executable(noktus_audio_recording tests/audio_recording.cpp)
    target_link_libraries(noktus_audio_recording PRIVATE noktus_audio SDL3::SDL3)
    add_test(NAME noktus_audio_recording COMMAND noktus_audio_recording)

    add_executable(noktus_display_frames tests/display_frames.cpp)
    target_link_libraries(noktus_display_frames PRIVATE noktus_vulkan SDL3::SDL3)
    add_test(NAME noktus_display_frames COMMAND noktus_display_frames)
    add_executable(noktus_skinning tests/skinning.cpp)
    target_link_libraries(noktus_skinning PRIVATE noktus_vulkan SDL3::SDL3)
    add_test(NAME noktus_skinning COMMAND noktus_skinning)
endif()
