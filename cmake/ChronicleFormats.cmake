# zstd, which the data's KTX2 textures are compressed with: the game reads them, and Noktus's converter, which writes them,
# takes this chronicle_zstd in Chronicle's build so both use the same library.
# scripts/port/flatpak_sources.py checks the Flatpak manifest stages each download here, as it does Kazarov's.
include_guard(GLOBAL)
include(FetchContent)
enable_language(C)

# zstd's own CMake installs its library and headers whatever is asked, so only its sources are fetched (no CMakeLists.txt
# lies in SOURCE_SUBDIR) and built here. Without its x86-64 assembly, so that every toolchain builds it the same.
FetchContent_Declare(zstd
    URL https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz
    URL_HASH SHA256=eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3
    SOURCE_SUBDIR sources-only)
FetchContent_MakeAvailable(zstd)
if(NOT TARGET chronicle_zstd)
    file(GLOB chronicle_zstd_sources CONFIGURE_DEPENDS
        ${zstd_SOURCE_DIR}/lib/common/*.c ${zstd_SOURCE_DIR}/lib/compress/*.c ${zstd_SOURCE_DIR}/lib/decompress/*.c)
    add_library(chronicle_zstd STATIC ${chronicle_zstd_sources})
    target_include_directories(chronicle_zstd SYSTEM PUBLIC ${zstd_SOURCE_DIR}/lib)
    target_compile_definitions(chronicle_zstd PRIVATE ZSTD_DISABLE_ASM)
    set_target_properties(chronicle_zstd PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
endif()
