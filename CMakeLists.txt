cmake_minimum_required(VERSION 4.1)

# Tilky deploys its runtime DLLs explicitly below. Disable vcpkg's app-local
# step so it cannot leave a partial or configuration-mismatched DLL set beside
# the executables.
set(VCPKG_APPLOCAL_DEPS OFF CACHE BOOL "Tilky handles runtime DLL deployment" FORCE)

project(Tilky_Engine VERSION 0.1.0 LANGUAGES C CXX)

# The Windows icon resource (TilkyIcon.rc) needs the resource compiler.
if(WIN32)
    enable_language(RC)
endif()

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

# Prevent Windows.h min/max macros from colliding with std::min / std::max
if(WIN32)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

option(TILKY_USE_IMGUI "Enable Dear ImGui editor UI" ON)

# ============================================================
# Build type / Tracy default
# ============================================================

string(TOUPPER "${CMAKE_BUILD_TYPE}" TILKY_BUILD_TYPE_UPPER)

set(TRACY_DIR "${CMAKE_CURRENT_SOURCE_DIR}/External/tracy")
set(TRACY_CLIENT_CPP "${TRACY_DIR}/public/TracyClient.cpp")

if(TILKY_BUILD_TYPE_UPPER STREQUAL "RELEASE"
        OR TILKY_BUILD_TYPE_UPPER STREQUAL "MINSIZEREL")
    set(TILKY_ENABLE_TRACY OFF CACHE BOOL "Enable Tracy profiler" FORCE)
else()
    option(TILKY_ENABLE_TRACY "Enable Tracy profiler" ON)
endif()

message(STATUS "TILKY_ENABLE_TRACY = ${TILKY_ENABLE_TRACY}")

# ============================================================
# Optimizations
# ============================================================

option(TILKY_ENABLE_LTO "Enable link-time optimization in optimized builds" ON)

option(TILKY_ENABLE_UNITY_BUILD "Enable CMake unity/jumbo builds for Tilky project targets" OFF)

set(TILKY_UNITY_BUILD_BATCH_SIZE "8" CACHE STRING
        "Maximum number of source files per generated unity translation unit"
)

include(CheckIPOSupported)

if(TILKY_ENABLE_LTO)
    check_ipo_supported(RESULT TILKY_IPO_SUPPORTED OUTPUT TILKY_IPO_ERROR)

    if(TILKY_IPO_SUPPORTED)
        set(TILKY_IPO_ENABLED ON)
    else()
        set(TILKY_IPO_ENABLED OFF)
        message(WARNING "IPO/LTO not supported: ${TILKY_IPO_ERROR}")
    endif()
endif()

# ccache: recompiles nothing it has compiled before (branch switches, clean
# rebuilds, fresh build folders). Used automatically when it's on PATH.
option(TILKY_USE_CCACHE "Compile through ccache when it is installed" ON)

set(TILKY_CCACHE_ENABLED OFF)

if(TILKY_USE_CCACHE AND NOT MSVC AND NOT CMAKE_CXX_COMPILER_LAUNCHER)
    find_program(TILKY_CCACHE_PROGRAM ccache)

    if(TILKY_CCACHE_PROGRAM)
        # The sloppiness settings let ccache cache sources built with the
        # precompiled headers below (see "Precompiled headers" in the ccache
        # manual), along with -fpch-preprocess. Depend mode reads the -MD
        # dependency file instead of running the preprocessor first, so a
        # cache miss (every edited file) costs about what it did without
        # ccache.
        set(TILKY_CCACHE_LAUNCHER
                "${CMAKE_COMMAND}" -E env
                "CCACHE_SLOPPINESS=pch_defines,time_macros,include_file_mtime,include_file_ctime"
                "CCACHE_DEPEND=1"
                "${TILKY_CCACHE_PROGRAM}"
        )
        set(CMAKE_C_COMPILER_LAUNCHER ${TILKY_CCACHE_LAUNCHER})
        set(CMAKE_CXX_COMPILER_LAUNCHER ${TILKY_CCACHE_LAUNCHER})

        if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            add_compile_options(-fpch-preprocess)
        endif()

        set(TILKY_CCACHE_ENABLED ON)
    endif()
endif()

message(STATUS "TILKY ccache = ${TILKY_CCACHE_ENABLED}")

# LLVM's lld links several times faster than GNU ld (on MSYS2:
# pacman -S mingw-w64-ucrt-x86_64-lld). GCC's LTO objects need GNU ld's
# plugin, so GCC builds that use LTO keep GNU ld.
option(TILKY_USE_LLD "Link with LLVM lld when the compiler can use it (GCC/Clang)" ON)

set(TILKY_LLD_ENABLED OFF)
get_property(TILKY_MULTI_CONFIG GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND TILKY_IPO_ENABLED
        AND (TILKY_MULTI_CONFIG OR TILKY_BUILD_TYPE_UPPER MATCHES "^(RELEASE|MINSIZEREL|RELWITHDEBINFO)$"))
    set(TILKY_LLD_ALLOWED OFF)
else()
    set(TILKY_LLD_ALLOWED ON)
endif()

if(TILKY_USE_LLD AND TILKY_LLD_ALLOWED AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    include(CheckLinkerFlag)
    check_linker_flag(CXX "-fuse-ld=lld" TILKY_LINKER_SUPPORTS_LLD)

    if(TILKY_LINKER_SUPPORTS_LLD)
        set(TILKY_LLD_ENABLED ON)
        set(TILKY_LLD_LINK_OPTIONS -fuse-ld=lld)

        # GCC hands long link lines to the linker in a response file quoted
        # the GNU way (CLion\ Projects), which lld on Windows splits at every
        # space in a path. GCC finds this re-quoting ld.lld (-B) before the
        # real one; see Tools/LldWrapper/LldWrapper.cpp.
        if(WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            get_filename_component(TILKY_COMPILER_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)
            find_program(TILKY_REAL_LLD NAMES ld.lld HINTS "${TILKY_COMPILER_DIR}" NO_CACHE)

            set(TILKY_LLD_WRAPPER_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/Tools/LldWrapper/LldWrapper.cpp")
            set(TILKY_LLD_WRAPPER_DIR "${CMAKE_BINARY_DIR}/LldWrapper")
            set(TILKY_LLD_WRAPPER "${TILKY_LLD_WRAPPER_DIR}/ld.lld.exe")
            set(TILKY_LLD_WRAPPER_CONFIG "${TILKY_LLD_WRAPPER_DIR}/LldWrapperConfig.h")
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${TILKY_LLD_WRAPPER_SOURCE}")

            # Rewritten only when it changes, so the wrapper isn't rebuilt
            # on every configure.
            file(CONFIGURE OUTPUT "${TILKY_LLD_WRAPPER_CONFIG}"
                    CONTENT "#define TILKY_REAL_LLD L\"@TILKY_REAL_LLD@\"\n"
                    @ONLY
            )

            if(NOT EXISTS "${TILKY_LLD_WRAPPER}"
                    OR "${TILKY_LLD_WRAPPER_SOURCE}" IS_NEWER_THAN "${TILKY_LLD_WRAPPER}"
                    OR "${TILKY_LLD_WRAPPER_CONFIG}" IS_NEWER_THAN "${TILKY_LLD_WRAPPER}")
                execute_process(
                        COMMAND "${CMAKE_CXX_COMPILER}" -std=c++20 -O2 -municode -static
                        "-I${TILKY_LLD_WRAPPER_DIR}"
                        "${TILKY_LLD_WRAPPER_SOURCE}"
                        -o "${TILKY_LLD_WRAPPER}"
                        RESULT_VARIABLE TILKY_LLD_WRAPPER_RESULT
                        ERROR_VARIABLE TILKY_LLD_WRAPPER_ERROR
                )

                if(NOT TILKY_LLD_WRAPPER_RESULT EQUAL 0)
                    file(REMOVE "${TILKY_LLD_WRAPPER}")
                    message(WARNING "Could not build the ld.lld wrapper, so linking with GNU ld:
${TILKY_LLD_WRAPPER_ERROR}")
                    set(TILKY_LLD_ENABLED OFF)
                endif()
            endif()

            list(APPEND TILKY_LLD_LINK_OPTIONS "-B${TILKY_LLD_WRAPPER_DIR}/")
        endif()

        if(TILKY_LLD_ENABLED)
            add_link_options(${TILKY_LLD_LINK_OPTIONS})
        endif()
    endif()
endif()

message(STATUS "TILKY lld = ${TILKY_LLD_ENABLED}")

function(tilky_configure_unity_build target_name)
    if(NOT TARGET ${target_name})
        message(FATAL_ERROR "tilky_configure_unity_build called for missing target: ${target_name}")
    endif()

    set_target_properties(${target_name} PROPERTIES
            UNITY_BUILD ${TILKY_ENABLE_UNITY_BUILD}
            UNITY_BUILD_MODE BATCH
            UNITY_BUILD_BATCH_SIZE ${TILKY_UNITY_BUILD_BATCH_SIZE}
            UNITY_BUILD_UNIQUE_ID TILKY_UNITY_BUILD_ID
    )
endfunction()

# ============================================================
# Packages
# ============================================================

find_package(OpenGL REQUIRED)
find_package(OpenAL CONFIG REQUIRED)
find_package(spdlog CONFIG REQUIRED)
find_package(SDL3 REQUIRED CONFIG COMPONENTS SDL3 Headers)
find_package(SDL3_image REQUIRED CONFIG)
find_package(Freetype REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(assimp CONFIG REQUIRED)
# Its Debug version reads a model several times slower. MSVC can't mix the two
# (different C++ runtimes), MinGW and Linux can.
get_target_property(TILKY_ASSIMP_RELEASE assimp::assimp IMPORTED_LOCATION_RELEASE)
if(NOT MSVC AND TILKY_ASSIMP_RELEASE)
    set_target_properties(assimp::assimp PROPERTIES MAP_IMPORTED_CONFIG_DEBUG Release)
endif()

# Vulkan renderer: volk loads Vulkan at runtime (no link against vulkan-1),
# vk-bootstrap picks the device, VMA allocates, glslang turns the GLSL
# shaders into SPIR-V when they're loaded.
find_package(VulkanHeaders CONFIG REQUIRED)
find_package(volk CONFIG REQUIRED)
find_package(VulkanMemoryAllocator CONFIG REQUIRED)
find_package(vk-bootstrap CONFIG REQUIRED)
find_package(glslang CONFIG REQUIRED)

# macOS has no Vulkan driver of its own: MoltenVK runs Vulkan on Metal.
# vcpkg has no MoltenVK port, so use TILKY_MOLTENVK_DYLIB when it's given,
# else the Vulkan SDK's or Homebrew's copy, else download the official
# universal (arm64 + x86_64) release. libMoltenVK.dylib is copied beside
# Tilky_Engine and Standalone (see below); VulkanContext.cpp loads it from
# there, and the exporter copies it into exported games.
if(APPLE)
    set(TILKY_MOLTENVK_VERSION "1.4.2")
    set(TILKY_MOLTENVK_SHA256 "f95765a6229cb7b915990a2890ce12ebe36a730b021545d3d52ae69ce4c4024e")
    set(TILKY_MOLTENVK_DYLIB "" CACHE FILEPATH "libMoltenVK.dylib to ship (empty = Vulkan SDK, Homebrew, or download)")

    if(NOT TILKY_MOLTENVK_DYLIB)
        find_library(TILKY_FOUND_MOLTENVK
                NAMES MoltenVK
                NAMES_PER_DIR
                HINTS "$ENV{VULKAN_SDK}/lib" /opt/homebrew/lib /usr/local/lib
                NO_CACHE
        )

        if(TILKY_FOUND_MOLTENVK)
            set(TILKY_MOLTENVK_DYLIB "${TILKY_FOUND_MOLTENVK}")
        else()
            set(moltenvk_archive "${CMAKE_BINARY_DIR}/_deps/MoltenVK-macos-${TILKY_MOLTENVK_VERSION}.tar")
            set(moltenvk_extract "${CMAKE_BINARY_DIR}/_deps/MoltenVK-${TILKY_MOLTENVK_VERSION}")
            set(moltenvk_dylib "${moltenvk_extract}/MoltenVK/MoltenVK/dynamic/dylib/macOS/libMoltenVK.dylib")

            if(NOT EXISTS "${moltenvk_dylib}")
                message(STATUS "Downloading MoltenVK ${TILKY_MOLTENVK_VERSION}")
                file(DOWNLOAD
                        "https://github.com/KhronosGroup/MoltenVK/releases/download/v${TILKY_MOLTENVK_VERSION}/MoltenVK-macos.tar"
                        "${moltenvk_archive}"
                        EXPECTED_HASH SHA256=${TILKY_MOLTENVK_SHA256}
                        SHOW_PROGRESS
                )
                file(MAKE_DIRECTORY "${moltenvk_extract}")
                file(ARCHIVE_EXTRACT
                        INPUT "${moltenvk_archive}"
                        DESTINATION "${moltenvk_extract}"
                        PATTERNS "MoltenVK/MoltenVK/dynamic/dylib/macOS/*" "MoltenVK/LICENSE"
                )
            endif()

            set(TILKY_MOLTENVK_DYLIB "${moltenvk_dylib}")
        endif()
    endif()

    if(NOT EXISTS "${TILKY_MOLTENVK_DYLIB}")
        message(FATAL_ERROR "MoltenVK not found: ${TILKY_MOLTENVK_DYLIB}")
    endif()

    # A Homebrew/SDK path is usually a symlink: ship the real file under the
    # name VulkanContext.cpp looks for.
    file(REAL_PATH "${TILKY_MOLTENVK_DYLIB}" TILKY_MOLTENVK_DYLIB)
    message(STATUS "Shipping MoltenVK from ${TILKY_MOLTENVK_DYLIB}")
endif()

# Added for EngineVersionManager (launcher-side engine version installer):
# cpr for HTTP downloads, minizip-ng for ZIP extraction. Both are added to
# Tilky_LauncherCore only (see target_link_libraries(Tilky_LauncherCore ...)
# below), which is linked into Tilky_Engine (its unified binary includes the
# launcher) but not into Tilky_Standalone, which has no need for either.
find_package(cpr CONFIG REQUIRED)
find_package(minizip-ng CONFIG REQUIRED)

# ============================================================
# GLAD
# ============================================================

add_library(glad STATIC
        External/glad/src/glad.c
)

target_include_directories(glad PUBLIC
        External/glad/include
)

target_link_libraries(glad PUBLIC
        OpenGL::GL
)

# ============================================================
# MIDI synths: ymfm (OPL3 emulator, BSD-3-Clause) and TinySoundFont
# (tsf.h MIT, tml.h zlib; header-only, implemented in MidiSynth.cpp)
# ============================================================

add_library(tilky_midi_libs STATIC
        External/ymfm/ymfm_opl.cpp
        External/ymfm/ymfm_adpcm.cpp
        External/ymfm/ymfm_pcm.cpp
)

target_include_directories(tilky_midi_libs PUBLIC
        External/ymfm
        External/TinySoundFont
)

# Songs are synthesized when they load: unoptimized, a 90 s song takes
# 30+ s on OPL. These stay optimized in Debug too (GCC/Clang; MSVC's Debug
# /RTC1 can't be mixed with /O2).
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(tilky_midi_libs PRIVATE -O2)
    set(TILKY_MIDI_SOURCE_OPTIONS -O2)
else()
    set(TILKY_MIDI_SOURCE_OPTIONS "")
endif()

# meshoptimizer's simplifier (MIT): the Mesh collider's Simplify setting.
# Optimized in Debug too, as the slider rebuilds the shape while it's dragged.
add_library(tilky_meshoptimizer STATIC
        External/meshoptimizer/simplifier.cpp
        External/meshoptimizer/allocator.cpp
)

target_include_directories(tilky_meshoptimizer PUBLIC
        External/meshoptimizer
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(tilky_meshoptimizer PRIVATE -O2)
endif()

# TinySoundFont's implementation lives in MidiSynth.cpp; keep it out of unity batches.
set_source_files_properties(
        src/Runtime/Sound/MidiSynth.cpp
        src/Runtime/Sound/OplMidi.cpp
        PROPERTIES
        SKIP_UNITY_BUILD_INCLUSION ON
        SKIP_PRECOMPILE_HEADERS ON
        COMPILE_OPTIONS "${TILKY_MIDI_SOURCE_OPTIONS}"
)

# Loading a model and drawing its picture is per-vertex and per-pixel work:
# several times slower unoptimized, so these are optimized in Debug too.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    set_source_files_properties(
            src/Runtime/Renderer/ModelCache.cpp
            src/Runtime/Renderer/ModelLoader.cpp
            src/Runtime/Renderer/ModelRig.cpp
            src/Runtime/CollisionMesh.cpp
            src/Editor/AssetBrowser/ModelPreview.cpp
            PROPERTIES
            SKIP_PRECOMPILE_HEADERS ON
            COMPILE_OPTIONS "$<$<CONFIG:Debug>:-O2>"
    )
endif()

# ============================================================
# Luau (the scripting language)
# ============================================================

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/External/luau/CMakeLists.txt")
    message(FATAL_ERROR "Luau not found at External/luau - run: git submodule update --init --recursive")
endif()

set(LUAU_BUILD_CLI OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(External/luau EXCLUDE_FROM_ALL)

# Scripts would crawl in a Debug build with an unoptimised interpreter.
if(NOT MSVC)
    foreach(luau_target Luau.VM Luau.CodeGen Luau.Compiler Luau.Bytecode Luau.Ast Luau.Analysis)
        target_compile_options(${luau_target} PRIVATE $<$<CONFIG:Debug>:-O2>)
    endforeach()
endif()

# ============================================================
# Dear ImGui
# ============================================================

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/External/imgui/imgui.h")
    add_library(imgui STATIC
            External/imgui/imgui.cpp
            External/imgui/imgui_draw.cpp
            External/imgui/imgui_tables.cpp
            External/imgui/imgui_widgets.cpp

            External/imgui/misc/cpp/imgui_stdlib.cpp

            External/imgui/backends/imgui_impl_sdl3.cpp
            External/imgui/backends/imgui_impl_sdlrenderer3.cpp
            External/imgui/backends/imgui_impl_opengl3.cpp
            External/imgui/backends/imgui_impl_vulkan.cpp

            src/Editor/Widgets/EditorFrames.cpp
    )

    # Widgets draw their frames through EditorFrames.cpp, so a UI design can
    # shape buttons, fields, tabs and rows without patching the submodule. No PCH here:
    # it was built without these macros.
    set_source_files_properties(External/imgui/imgui_widgets.cpp PROPERTIES
            COMPILE_DEFINITIONS "RenderFrame=TilkyRenderFrame;RenderFrameBorder=TilkyRenderFrameBorder;RenderTextClipped=TilkyRenderTextClipped;RenderTextEllipsis=TilkyRenderTextEllipsis;CalcTextSize=TilkyCalcTextSize;Selectable=TilkySelectable;CollapsingHeader=TilkyCollapsingHeader;SeparatorText=TilkySeparatorText"
            SKIP_PRECOMPILE_HEADERS ON
            SKIP_UNITY_BUILD_INCLUSION ON
    )

    target_include_directories(imgui PUBLIC
            External/imgui
            External/imgui/backends
    )

    target_link_libraries(imgui PUBLIC
            SDL3::SDL3
            SDL3::Headers
            OpenGL::GL
            volk::volk_headers
            Vulkan::Headers
    )

    # The Vulkan backend gets its functions from volk, like the renderer.
    target_compile_definitions(imgui PUBLIC
            IMGUI_IMPL_VULKAN_USE_VOLK
            VK_NO_PROTOTYPES
    )

    target_precompile_headers(imgui PRIVATE
            <cstdint>
            <cstdlib>
            <cstring>
            <cmath>
            <algorithm>
            <string>
            <vector>
    )
else()
    message(FATAL_ERROR "Dear ImGui not found at External/imgui/imgui.h")
endif()

# ============================================================
# ImGui text editor
# ============================================================

add_library(imgui_text_editor STATIC
        External/ImGuiColorTextEdit/TextEditor.cpp
)

target_include_directories(imgui_text_editor PUBLIC
        External/ImGuiColorTextEdit
)

target_link_libraries(imgui_text_editor PUBLIC
        imgui
)

# ============================================================
# Tracy Profiler
# ============================================================

if(TILKY_ENABLE_TRACY)
    if(EXISTS "${TRACY_CLIENT_CPP}")
        add_library(TracyClient STATIC
                "${TRACY_CLIENT_CPP}"
        )

        target_include_directories(TracyClient PUBLIC
                "${TRACY_DIR}/public"
        )

        # Generator expression so multi-config generators (Visual Studio, used
        # by CI) also strip Tracy from Release/MinSizeRel, where
        # CMAKE_BUILD_TYPE is empty at configure time.
        target_compile_definitions(TracyClient PUBLIC
                $<$<NOT:$<CONFIG:Release,MinSizeRel>>:TRACY_ENABLE>
        )

        if(WIN32)
            target_link_libraries(TracyClient PUBLIC
                    ws2_32
                    wsock32
                    dbghelp
                    secur32
            )
        endif()
    else()
        message(WARNING "Tracy is enabled, but TracyClient.cpp was not found at: ${TRACY_CLIENT_CPP}")
        message(WARNING "Disabling TracyClient target. Either add External/tracy or configure with -DTILKY_ENABLE_TRACY=OFF")
        set(TILKY_ENABLE_TRACY OFF CACHE BOOL "Enable Tracy profiler" FORCE)
    endif()
endif()

# ============================================================
# Shared project system
# ============================================================

# Where the game's files come from: disk, or an exported game's encrypted
# Data.pak (Headers/Engine/AssetFS.hpp). PackKeySlot.cpp holds the key slot
# the exporter patches in a copied runtime.
add_library(Tilky_AssetFS STATIC
        src/Engine/AssetFS.cpp
        src/Engine/PackKeySlot.cpp
        Headers/Engine/AssetFS.hpp
)

target_include_directories(Tilky_AssetFS PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

set_target_properties(Tilky_AssetFS PROPERTIES CXX_SCAN_FOR_MODULES OFF)

add_library(Tilky_Project STATIC
        src/Project/ProjectManager.cpp
        Headers/Project/ProjectManager.hpp
        src/Project/FileDialogs.cpp
        Headers/Project/FileDialogs.hpp
)

target_include_directories(Tilky_Project PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(Tilky_Project PUBLIC
        Tilky_AssetFS
        SDL3::SDL3
        SDL3::Headers
        spdlog::spdlog
        nlohmann_json::nlohmann_json
)

target_compile_definitions(Tilky_Project PUBLIC
        TILKY_CONTENT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
)

tilky_configure_unity_build(Tilky_Project)

if (WIN32)
    # The Explorer folder and save dialogs (FileDialogs). windows.h stays out
    # of the unity batches so its macros can't leak into other sources.
    target_link_libraries(Tilky_Project PUBLIC ole32 shell32 uuid)
    set_source_files_properties(src/Project/FileDialogs.cpp PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
endif ()

# ============================================================
# Shared localisation system
# ============================================================

add_library(Tilky_Local STATIC
        src/Engine/Local/Local.cpp
        Headers/Engine/Local/Local.hpp
)

target_include_directories(Tilky_Local PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(Tilky_Local PUBLIC
        Tilky_AssetFS
        SDL3::SDL3
        SDL3::Headers
        spdlog::spdlog
        nlohmann_json::nlohmann_json
)

target_compile_definitions(Tilky_Local PUBLIC
        TILKY_CONTENT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
)

tilky_configure_unity_build(Tilky_Local)

# ============================================================
# Runtime source list
# ============================================================

set(TILKY_RUNTIME_SOURCES
        src/Runtime/Renderer/OpenGL/OpenGLTexture.cpp
        src/Runtime/Renderer/Core/RendererCoreTextures.cpp
        src/Runtime/Renderer/Core/RendererCoreText.cpp
        src/Runtime/Renderer/Core/RendererCoreScene.cpp
        src/Runtime/Renderer/Core/RendererCoreShadows.cpp
        src/Runtime/Renderer/Core/RendererCoreUILights.cpp
        Headers/Runtime/Renderer/RendererCore.hpp
        src/Runtime/Renderer/Vulkan/VulkanContext.cpp
        src/Runtime/Renderer/Vulkan/VulkanShaders.cpp
        src/Runtime/Renderer/Vulkan/VulkanTextures.cpp
        src/Runtime/Renderer/Vulkan/VulkanScene.cpp
        src/Runtime/Renderer/Vulkan/VulkanWallBuild.cpp
        src/Runtime/Renderer/Vulkan/VulkanShadows.cpp
        src/Runtime/Renderer/Vulkan/VulkanModel.cpp
        src/Runtime/Renderer/Vulkan/VulkanEditor2D.cpp
        src/Runtime/Renderer/Vulkan/VulkanInit.cpp
        Headers/Runtime/Renderer/Vulkan/Vulkan.hpp

        src/Engine/GameTime.cpp
        src/Engine/ThreadPool.cpp
        Headers/Engine/ThreadPool.hpp
        src/Engine/FolderWatcher.cpp
        src/Engine/AssetFileIndex.cpp
        Headers/Engine/AssetFileIndex.hpp
        src/Engine/WadReader.cpp
        Headers/Engine/WadReader.hpp
        src/Engine/WadRebuild.cpp
        Headers/Engine/WadRebuild.hpp
        src/Engine/InputManager.cpp

        src/Objects/Entity.cpp
        src/Objects/Components.cpp
        src/Objects/Level.cpp
        src/Objects/Event.cpp
        src/Objects/Dispatch.cpp
        src/Objects/FlipbookAsset.cpp
        src/Objects/MaterialAsset.cpp
        src/Objects/ModelAnimationAsset.cpp
        src/Objects/Prefab.cpp
        src/Objects/SectorPreset.cpp
        src/Objects/EntityTransfer.cpp
        src/Objects/UILayouts.cpp

        src/Runtime/Gameplay/PlayerControllerSystem.cpp
        src/Runtime/Gameplay/GameFunctions.cpp
        src/Runtime/Gameplay/FlipbookSystem.cpp
        src/Runtime/Gameplay/ModelAnimationSystem.cpp
        src/Runtime/Gameplay/ParticleSystem.cpp
        src/Runtime/Gameplay/PathfinderSystem.cpp
        src/Runtime/Gameplay/MonsterAISystem.cpp
        src/Runtime/Gameplay/UIButtonSystem.cpp
        src/Runtime/Gameplay/AutomapSystem.cpp
        src/Runtime/Gameplay/PlayerCamera.cpp

        src/Runtime/RuntimeSession.cpp
        src/Runtime/LevelSystem.cpp
        src/Runtime/LevelTransfer.cpp
        src/Runtime/EventSystem.cpp
        src/Runtime/SaveWriter.cpp
        src/Runtime/SaveSystem.cpp
        src/Runtime/ObjectStateSaves.cpp
        src/Runtime/GameSaves.cpp

        src/Runtime/Sound/SoundManager.cpp
        src/Runtime/Sound/AudioSystem.cpp
        src/Runtime/Sound/MusicPlayer.cpp
        src/Runtime/Sound/SoundDecoders.cpp
        src/Runtime/Sound/MidiSynth.cpp
        src/Runtime/Sound/OplMidi.cpp

        src/Runtime/Scripting/Lua/LuaWallBindings.cpp
        src/Runtime/Scripting/Lua/LuaSectorBindings.cpp

        src/Runtime/Renderer/RendererMath.cpp
        src/Runtime/Renderer/RendererFactory.cpp
        src/Runtime/Renderer/WindowIcon.cpp
        Headers/Runtime/Renderer/WindowIcon.hpp
        src/Runtime/Renderer/OpenGL/OpenGLInit.cpp
        src/Runtime/Renderer/OpenGL/OpenGLText.cpp
        src/Runtime/Renderer/OpenGL/OpenGLMapBuild.cpp
        src/Runtime/Renderer/OpenGL/OpenGLWallBuild.cpp
        src/Runtime/Renderer/OpenGL/OpenGLShadows.cpp
        src/Runtime/Renderer/OpenGL/OpenGLUpdate.cpp
        src/Runtime/Renderer/OpenGL/OpenGLDestroy.cpp
        src/Runtime/Renderer/OpenGL/OpenGLBackground.cpp
        src/Runtime/Renderer/OpenGL/OpenGLGateway.cpp
        src/Runtime/Renderer/OpenGL/OpenGLUI.cpp
        src/Runtime/Renderer/OpenGL/OpenGLEditor2D.cpp
        src/Runtime/Renderer/OpenGL/OpenGLPostShaders.cpp
        src/Runtime/Renderer/Vulkan/VulkanPostShaders.cpp
        src/Runtime/Renderer/OpenGL/OpenGL.cpp
        src/Runtime/Renderer/PostShaders.cpp
        Headers/Runtime/Renderer/PostShaders.hpp

        src/Runtime/PhysicsSystem.cpp
        src/Runtime/Blockmap.cpp
        src/Runtime/CollisionMesh.cpp

        src/Runtime/Scripting/Lua/LuauBind.cpp
        src/Runtime/Scripting/Lua/LuaSystem.cpp
        src/Runtime/Scripting/Lua/LuaWrapperCache.cpp
        src/Runtime/Scripting/Lua/LuaBindingMetadata.cpp
        src/Runtime/Scripting/Lua/LuaVectorBindings.cpp
        src/Runtime/Scripting/Lua/LuaScriptCompiler.cpp
        src/Runtime/Scripting/Lua/LuaComponentBindings.cpp
        src/Runtime/Scripting/Lua/LuaGameplayComponentBindings.cpp
        src/Runtime/Scripting/Lua/LuaCharacterComponentBindings.cpp
        src/Runtime/Scripting/Lua/LuaUIComponentBindings.cpp
        src/Runtime/Scripting/Lua/LuaEntityBindings.cpp
        src/Runtime/Scripting/Lua/LuaInputBindings.cpp
        src/Runtime/Scripting/Lua/LuaMathBindings.cpp
        src/Runtime/Scripting/Lua/LuaEditorFunctionBindings.cpp
        src/Runtime/Scripting/Lua/LuaGameBindings.cpp
        src/Runtime/Scripting/Lua/LuaSavingBindings.cpp
        src/Runtime/Scripting/Lua/LuaMusicBindings.cpp
        src/Runtime/Scripting/Lua/LuaRendererBindings.cpp

        src/Math/Geometry/Geometry.cpp

        src/Map/LevelManager.cpp
        src/Map/LevelSerialization.cpp
        src/Map/LevelSerializationEvents.cpp
        src/Project/AssetSets.cpp
        src/Project/DefaultAssets.cpp
        src/Project/AutomapSettings.cpp
        src/Project/MessageTemplates.cpp
        src/Map/MapQueries.cpp
        src/Map/SectorLighting.cpp
        src/Map/WallPieces.cpp
        src/Map/Gateways.cpp
        src/Map/TextureTiling.cpp
        # BACKWARD COMPATIBILITY (remove in 3.0.0): see Headers/Map/EntityScaleUpgrade.hpp.
        src/Map/EntityScaleUpgrade.cpp

        src/UISytem.cpp
        src/UITextLayout.cpp

        Headers/Objects/Types.hpp
        Headers/Objects/Entity.hpp
        Headers/Objects/Level.hpp
        Headers/Objects/Components.hpp
        Headers/Objects/Sector.hpp
        Headers/Objects/Wall.hpp
        Headers/Objects/Loadables.hpp
        Headers/Objects/FlipbookAsset.hpp
        Headers/Objects/ModelAnimationAsset.hpp
        Headers/Objects/ModelPose.hpp
        Headers/Objects/Prefab.hpp
        Headers/Objects/EntityTransfer.hpp
        Headers/Objects/UILayouts.hpp
        Headers/Runtime/LevelTransfer.hpp
        Headers/Objects/LuaWrappers.hpp

        Headers/Map/LevelManager.hpp
        Headers/Map/LevelSerialization.hpp
        Headers/Map/MapQueries.hpp
        Headers/Map/SectorLighting.hpp
        Headers/Map/WallPieces.hpp
        Headers/Map/Gateways.hpp
        Headers/Map/TextureTiling.hpp

        Headers/Math/Geometry/Geometry.hpp
        Headers/Math/Vector/Vector2Math.hpp
        Headers/Math/Vector/Vector3Math.hpp

        Headers/Runtime/Sound/SoundManager.hpp
        Headers/Runtime/Sound/AudioSystem.hpp
        Headers/Runtime/RuntimeSession.hpp
        Headers/Runtime/LevelSystem.hpp
        Headers/Runtime/Scripting/Lua/LuaScripting.hpp
        Headers/Runtime/Gameplay/CameraSystem.hpp
        Headers/Runtime/Gameplay/GameFunctions.hpp
        Headers/Runtime/Gameplay/FlipbookSystem.hpp
        Headers/Runtime/Gameplay/ModelAnimationSystem.hpp
        Headers/Runtime/Gameplay/ParticleSystem.hpp
        Headers/Runtime/Gameplay/PathfinderSystem.hpp
        Headers/Runtime/Gameplay/MonsterAISystem.hpp
        Headers/Runtime/Gameplay/UIButtonSystem.hpp

        Headers/Runtime/Renderer/IRenderer.hpp
        Headers/Runtime/Renderer/RendererBackend.hpp
        Headers/Runtime/Renderer/RendererFactory.hpp
        Headers/Runtime/Renderer/RendererMath.hpp
        Headers/Runtime/Renderer/OpenGL/OpenGL.hpp

        Headers/Runtime/PhysicsSystem.hpp
        Headers/Runtime/Blockmap.hpp
        Headers/Runtime/CollisionMesh.hpp
        Headers/UISystem.hpp
        Headers/UITextLayout.hpp
        Headers/Math/Quaternion/Quaternion.hpp
        Headers/TagRegistry.hpp
        src/TagRegistry.cpp
        Headers/GlobalEventVariables.hpp
        src/GlobalEventVariables.cpp

        src/Runtime/Renderer/OpenGL/OpenGLModel.cpp
        src/Runtime/Renderer/ModelCache.cpp
        src/Runtime/Renderer/ModelLoader.cpp
        src/Runtime/Renderer/ModelRig.cpp
        Headers/Runtime/Renderer/ModelLoader.hpp
        Headers/Runtime/Renderer/ModelRig.hpp
)

# ============================================================
# Build-generated unified executable sources
# Repository source files are not modified.
# ============================================================

set(TILKY_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/Generated")
file(MAKE_DIRECTORY "${TILKY_GENERATED_DIR}")

# ============================================================
# Shaders compiled into the executables
# (Headers/Runtime/Renderer/EmbeddedShaders.hpp). Editing a .glsl
# regenerates the file; adding one re-runs the configure.
# Its own library, so one target owns the generating command.
# ============================================================

file(GLOB_RECURSE TILKY_SHADER_FILES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/*.glsl"
)
set(TILKY_GENERATED_EMBEDDED_SHADERS "${TILKY_GENERATED_DIR}/EmbeddedShaders.generated.cpp")

add_custom_command(
        OUTPUT "${TILKY_GENERATED_EMBEDDED_SHADERS}"
        COMMAND ${CMAKE_COMMAND}
        "-DSHADER_DIR=${CMAKE_CURRENT_SOURCE_DIR}/Shaders"
        "-DOUTPUT=${TILKY_GENERATED_EMBEDDED_SHADERS}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedShaders.cmake"
        DEPENDS ${TILKY_SHADER_FILES} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedShaders.cmake"
        COMMENT "Embedding shaders"
        VERBATIM
)

# The Vulkan shader cache's key: a hash of the translator's source, so a
# rebuild that only touched a header it includes keeps the cache.
set(TILKY_GENERATED_VULKAN_STAMP "${TILKY_GENERATED_DIR}/VulkanTranslatorStamp.generated.cpp")

add_custom_command(
        OUTPUT "${TILKY_GENERATED_VULKAN_STAMP}"
        COMMAND ${CMAKE_COMMAND}
        "-DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime/Renderer/Vulkan/VulkanShaders.cpp"
        "-DOUTPUT=${TILKY_GENERATED_VULKAN_STAMP}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/VulkanTranslatorStamp.cmake"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/Runtime/Renderer/Vulkan/VulkanShaders.cpp"
                "${CMAKE_CURRENT_SOURCE_DIR}/cmake/VulkanTranslatorStamp.cmake"
        COMMENT "Hashing the Vulkan shader translator"
        VERBATIM
)

add_library(Tilky_EmbeddedShaders STATIC
        "${TILKY_GENERATED_EMBEDDED_SHADERS}"
        "${TILKY_GENERATED_VULKAN_STAMP}"
        Headers/Runtime/Renderer/EmbeddedShaders.hpp
)
target_include_directories(Tilky_EmbeddedShaders PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
set_target_properties(Tilky_EmbeddedShaders PROPERTIES CXX_SCAN_FOR_MODULES OFF)

# Untouched LauncherMain copy for the separate launcher executable.
# The original source is renamed to TilkyLauncherMain for Tilky_Engine.
set(TILKY_GENERATED_LAUNCHER_MAIN
        "${TILKY_GENERATED_DIR}/LauncherMain.generated.cpp"
)

configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/src/Launcher/LauncherMain.cpp"
        "${TILKY_GENERATED_LAUNCHER_MAIN}"
        COPYONLY
)

set_source_files_properties(
        "${TILKY_GENERATED_LAUNCHER_MAIN}"
        PROPERTIES
        SKIP_PRECOMPILE_HEADERS ON
        SKIP_UNITY_BUILD_INCLUSION ON
)

# The editor currently starts tilky_exporter as a separate executable. Generate
# a build-tree copy that starts Tilky_Engine --export instead, keeping the final
# runtime directory limited to Tilky_Engine and Standalone.
set(TILKY_MAP_EDITOR_UI_SOURCE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/Editor/MapEditor/MapEditorUI.cpp"
)
set(TILKY_GENERATED_MAP_EDITOR_UI
        "${TILKY_GENERATED_DIR}/MapEditorUI.generated.cpp"
)

set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${TILKY_MAP_EDITOR_UI_SOURCE}"
)

file(READ "${TILKY_MAP_EDITOR_UI_SOURCE}" TILKY_MAP_EDITOR_UI_CONTENT)

string(FIND "${TILKY_MAP_EDITOR_UI_CONTENT}"
        [=[engineBasePath / "tilky_exporter.exe"]=]
        TILKY_EXPORTER_WINDOWS_PATH_POSITION
)
string(FIND "${TILKY_MAP_EDITOR_UI_CONTENT}"
        [=[engineBasePath / "tilky_exporter"]=]
        TILKY_EXPORTER_UNIX_PATH_POSITION
)
string(FIND "${TILKY_MAP_EDITOR_UI_CONTENT}"
        [=[L"\"" + exporterExe.wstring() + L"\" " +]=]
        TILKY_EXPORTER_WINDOWS_COMMAND_POSITION
)
string(FIND "${TILKY_MAP_EDITOR_UI_CONTENT}"
        [=[exporterExe.c_str(), exporterExe.c_str(),]=]
        TILKY_EXPORTER_UNIX_COMMAND_POSITION
)

if(TILKY_EXPORTER_WINDOWS_PATH_POSITION EQUAL -1 OR
        TILKY_EXPORTER_WINDOWS_COMMAND_POSITION EQUAL -1 OR
        TILKY_EXPORTER_UNIX_PATH_POSITION EQUAL -1 OR
        TILKY_EXPORTER_UNIX_COMMAND_POSITION EQUAL -1)
    message(FATAL_ERROR
            "MapEditorUI.cpp exporter code no longer matches the CMake-only integration"
    )
endif()

string(REPLACE
        [=[engineBasePath / "tilky_exporter.exe"]=]
        [=[engineBasePath / "Tilky_Engine.exe"]=]
        TILKY_MAP_EDITOR_UI_CONTENT
        "${TILKY_MAP_EDITOR_UI_CONTENT}"
)
string(REPLACE
        [=[engineBasePath / "tilky_exporter"]=]
        [=[engineBasePath / "Tilky_Engine"]=]
        TILKY_MAP_EDITOR_UI_CONTENT
        "${TILKY_MAP_EDITOR_UI_CONTENT}"
)
string(REPLACE
        [=[L"\"" + exporterExe.wstring() + L"\" " +]=]
        [=[L"\"" + exporterExe.wstring() + L"\" --export " +]=]
        TILKY_MAP_EDITOR_UI_CONTENT
        "${TILKY_MAP_EDITOR_UI_CONTENT}"
)
string(REPLACE
        [=[exporterExe.c_str(), exporterExe.c_str(),]=]
        [=[exporterExe.c_str(), exporterExe.c_str(), "--export",]=]
        TILKY_MAP_EDITOR_UI_CONTENT
        "${TILKY_MAP_EDITOR_UI_CONTENT}"
)

file(WRITE "${TILKY_GENERATED_MAP_EDITOR_UI}"
        "${TILKY_MAP_EDITOR_UI_CONTENT}"
)

# LauncherMain.cpp and EngineMain.cpp already contain their own main functions.
# Rename those functions for this target and provide one generated dispatcher.
set(TILKY_GENERATED_ENTRY
        "${TILKY_GENERATED_DIR}/TilkyUnifiedEntry.generated.cpp"
)

file(WRITE "${TILKY_GENERATED_ENTRY}" [=[
#include <cstring>

#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>

int TilkyLauncherMain(int argc, char** argv);
int TilkyEditorMain(int argc, char** argv);
int TilkyExporterMain(int argc, char** argv);

int main(const int argc, char** argv) {
    SDL_SetMainReady();

    if (argc > 1 && std::strcmp(argv[1], "--export") == 0)
        return TilkyExporterMain(argc - 1, argv + 1);

    for (int i = 1; i < argc; ++i)
        if (std::strcmp(argv[i], "--project") == 0)
            return TilkyEditorMain(argc, argv);

    return TilkyLauncherMain(argc, argv);
}
]=])

# ============================================================
# Editor source list
# ============================================================

set(TILKY_SHARED_SUPPORT_SOURCES
        src/Editor/EditorState.cpp
        src/Editor/EditorSaveLoad.cpp
        src/Runtime/RuntimeEditor/EditorFunctions.cpp

        # Visual Scripts: LuaSystem reads them like any script
        Headers/Editor/VS/VS.hpp
        src/Editor/VS/VS.cpp
        Headers/Editor/VS/VSBlocks.hpp
        src/Editor/VS/VSBlocks.cpp
        Headers/Editor/VS/VSMerge.hpp
        src/Editor/VS/VSMerge.cpp
        Headers/Editor/VS/VSPriority.hpp
        src/Editor/VS/VSPriority.cpp
        Headers/Editor/VS/VSCompiler.hpp
        src/Editor/VS/VSCompiler.cpp
        Headers/Editor/VS/VSFile.hpp
        src/Editor/VS/VSFile.cpp
)

set(TILKY_EDITOR_SOURCES
        src/Editor/MapEditor/MapEditorDrawing.cpp
        src/Editor/MapEditor/MapEditorFrame.cpp
        src/Editor/MapEditor/MapEditorGeometry.cpp
        ${TILKY_GENERATED_MAP_EDITOR_UI}
        src/Editor/MapEditor/MapEditorInput.cpp

        src/Editor/Widgets/ImGuiDrawFunctions.cpp
        src/Editor/Widgets/ComponentClipboard.cpp
        Headers/Editor/Widgets/ComponentClipboard.hpp

        src/Editor/Editor.cpp
        src/Editor/AssetBrowser/EditorTextureCache.cpp
        src/Editor/AssetBrowser/ModelPreview.cpp
        src/Editor/AssetBrowser/AssetBrowser.cpp
        src/Editor/AssetBrowser/AssetReferences.cpp
        src/Editor/AssetEditors/FlipbookEditor.cpp
        src/Editor/AssetEditors/MaterialEditor.cpp
        src/Editor/AssetEditors/MaterialReplace.cpp
        src/Editor/AssetEditors/ModelAnimationEditor.cpp
        src/Editor/AssetEditors/PrefabEditor.cpp
        src/Editor/AssetEditors/VisualScriptEditor.cpp
        src/Editor/MapEditor/WallSnap.cpp
        src/Editor/MapEditor/EventLinks.cpp
        Headers/Editor/MapEditor/EventLinks.hpp
        src/Editor/MapEditor/TagExplorer.cpp
        Headers/Editor/MapEditor/TagExplorer.hpp
        src/Editor/MapEditor/TagIdsInUse.cpp
        Headers/Editor/MapEditor/TagIdsInUse.hpp
        src/Editor/MapEditor/Comments.cpp
        Headers/Editor/MapEditor/Comments.hpp
        src/Editor/MapEditor/ObjExport.cpp
        Headers/Editor/MapEditor/ObjExport.hpp
        src/Editor/Wad/WadImport.cpp
        Headers/Editor/Wad/WadImport.hpp
        src/Editor/Wad/WadSwap.cpp
        Headers/Editor/Wad/WadSwap.hpp
        src/Editor/Wad/WadLevels.cpp
        Headers/Editor/Wad/WadLevels.hpp
        src/Editor/Wad/WadFolders.cpp
        Headers/Editor/Wad/WadFolders.hpp
        src/Editor/Widgets/CommandPalette.cpp
        Headers/Editor/Widgets/CommandPalette.hpp
        src/Editor/CodeEditor/ScriptIntellisense.cpp
        src/Editor/CodeEditor/ScriptTypeCheck.cpp
        src/Editor/CodeEditor/GlslIntellisense.cpp
        Headers/Editor/CodeEditor/ScriptIntellisense.hpp
        Headers/Editor/CodeEditor/ScriptTypeCheck.hpp
        Headers/Editor/CodeEditor/GlslIntellisense.hpp

        src/Map/MapTopology.cpp
        Headers/Map/MapTopology.hpp

        src/Runtime/RuntimeEditor/RuntimeEditor.cpp
        src/Runtime/RuntimeEditor/TransformGizmo.cpp
        src/Runtime/RuntimeEditor/MultiEdit.cpp

        src/Editor/HierarchyRows.cpp
        src/Editor/UIEditor/UIEditorUI.cpp
        src/Editor/UIEditor/UIEditorInput.cpp
        src/Editor/UIEditor/UIEditorDraw.cpp
        src/Editor/UIEditor/UIEditorFrame.cpp

        Headers/Editor/AssetBrowser/AssetBrowser.hpp
        Headers/Editor/AssetEditors/FlipbookEditor.hpp
        Headers/Editor/AssetEditors/ModelAnimationEditor.hpp
        Headers/Editor/AssetEditors/PrefabEditor.hpp
        Headers/Editor/AssetBrowser/EditorTextureCache.hpp
        Headers/Editor/AssetBrowser/ModelPreview.hpp
        Headers/Editor/Widgets/EditorFrames.hpp
        Headers/Editor/Widgets/ImGuiDrawFunctions.hpp

        Headers/Runtime/RuntimeEditor/EditorFunctions.hpp
        Headers/Runtime/RuntimeEditor/RuntimeEditor.hpp
        Headers/Runtime/RuntimeEditor/TransformGizmo.hpp

        Headers/Runtime/Gameplay/GameFunctions.hpp
        Headers/Objects/RayHit.hpp
        Headers/Map/LevelSerialization.hpp
        Headers/Runtime/PhysicsSystem.hpp
        Headers/Runtime/Blockmap.hpp
        Headers/Runtime/CollisionMesh.hpp
        Headers/Math/Constants.hpp
        Headers/Math/SIMD/SSECompat.hpp
        Headers/Objects/ComponentRegistry.hpp
        Headers/Objects/ScriptPublicType.hpp
        Headers/TagRegistry.hpp
        src/TagRegistry.cpp
        Headers/GlobalEventVariables.hpp
        src/GlobalEventVariables.cpp
        Headers/Objects/Event.hpp
        Headers/Runtime/EventSystem.hpp
        Headers/Math/MathFunctions.hpp
        Headers/Objects/Linedef.hpp
        Headers/Engine/Profiler/Profiler.hpp
        src/Engine/Profiler.cpp
)

# ============================================================
# Shared and per-target runtime sources
#
# Most runtime sources compile the same for the editor and the game, so they
# are built once (Tilky_RuntimeCommon, below) and linked into both. The
# variant sources use #ifdef TILKY_STANDALONE / TILKY_USE_IMGUI around ImGui
# or editor-only code the game doesn't link, so each executable compiles its
# own copy. Shared code that only needs to know which executable it's in
# asks BuildVariant::IsStandalone().
#
# Headers must have one layout in both executables: no TILKY_STANDALONE
# inside a struct, a class or an inline function, or the shared objects and
# the per-target ones disagree.
#
# With Tracy on, Tilky_Engine's runtime code has Tracy zones and the game's
# doesn't (the client opens a network port), so then nothing is shared and
# both executables compile every runtime source, as before.
# ============================================================

set(TILKY_VARIANT_SOURCES
        src/Engine/BuildVariant.cpp
        Headers/Engine/BuildVariant.hpp
        src/Engine/InputManager.cpp
        src/Engine/Profiler.cpp
        src/Runtime/RuntimeSession.cpp
        src/Runtime/Renderer/OpenGL/OpenGLInit.cpp
        src/Runtime/Renderer/OpenGL/OpenGLUpdate.cpp
        src/Runtime/Renderer/OpenGL/OpenGL.cpp
        src/Runtime/Renderer/OpenGL/OpenGLDestroy.cpp
        src/Runtime/Renderer/Core/RendererCoreTextures.cpp
        src/Runtime/Renderer/Vulkan/VulkanScene.cpp
        src/Runtime/Renderer/Vulkan/VulkanInit.cpp
        src/Editor/EditorSaveLoad.cpp
)

set(TILKY_RUNTIME_COMMON_SOURCES
        ${TILKY_RUNTIME_SOURCES}
        ${TILKY_SHARED_SUPPORT_SOURCES}
)
list(REMOVE_ITEM TILKY_RUNTIME_COMMON_SOURCES ${TILKY_VARIANT_SOURCES})

# Some runtime sources are listed with the editor's too; one copy only.
list(REMOVE_ITEM TILKY_EDITOR_SOURCES ${TILKY_RUNTIME_COMMON_SOURCES} ${TILKY_VARIANT_SOURCES})

if(TILKY_ENABLE_TRACY AND TARGET TracyClient)
    set(TILKY_SHARE_RUNTIME_OBJECTS OFF)
    set(TILKY_PER_TARGET_RUNTIME_SOURCES
            ${TILKY_VARIANT_SOURCES}
            ${TILKY_RUNTIME_COMMON_SOURCES}
    )
else()
    set(TILKY_SHARE_RUNTIME_OBJECTS ON)
    set(TILKY_PER_TARGET_RUNTIME_SOURCES
            ${TILKY_VARIANT_SOURCES}
    )
endif()

message(STATUS "TILKY shared runtime objects = ${TILKY_SHARE_RUNTIME_OBJECTS}")

# ============================================================
# Combined editor + runtime engine source list
# ============================================================

set(TILKY_ENGINE_SOURCES
        ${TILKY_PER_TARGET_RUNTIME_SOURCES}
        ${TILKY_EDITOR_SOURCES}
        Headers/Math/MathHelpers.hpp
)

# ============================================================
# Common engine precompiled headers
# ============================================================

set(TILKY_ENGINE_PCH_HEADERS
        <vector>
        <string>
        <string_view>
        <array>
        <memory>
        <optional>
        <map>
        <unordered_map>
        <unordered_set>
        <algorithm>
        <cmath>
        <cstdint>
        <limits>
        <fstream>
        <filesystem>

        <SDL3/SDL.h>
        <nlohmann/json.hpp>
        <spdlog/spdlog.h>
)

# ============================================================
# Luau's internal headers
# ============================================================

# LuauBind.cpp looks inside a function (shared_upvalue, first_parameter),
# which the public API can't do. Only this file sees them, and it can't share a unity build.
set_source_files_properties(
        src/Runtime/Scripting/Lua/LuauBind.cpp
        PROPERTIES
        INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/External/luau/VM/src"
        SKIP_UNITY_BUILD_INCLUSION ON
)

# ============================================================
# Project templates
#
# Every Templates/<id>/ folder holding project/project.tilky becomes
# LauncherAssets/Templates/<id>.zip (the contents of project/), plus
# <id>.json (copied from template.json) and <id>.png (from thumbnail.png,
# optional). The launcher's Create Project window reads them from the
# engine version a new project is pinned to - see ProjectTemplates.hpp.
# Dot-files and dot-folders (.luals, .luarc.json, ...) the editor writes
# while a template is being worked on are left out of the ZIP.
# ============================================================

set(TILKY_TEMPLATES_BUILD_DIR "${CMAKE_BINARY_DIR}/ProjectTemplates")
set(TILKY_TEMPLATE_FILES "")

file(GLOB TILKY_TEMPLATE_DIRS LIST_DIRECTORIES true CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/Templates/*"
)

foreach(template_dir IN LISTS TILKY_TEMPLATE_DIRS)
    if(NOT EXISTS "${template_dir}/project/project.tilky")
        continue()
    endif()

    get_filename_component(template_id "${template_dir}" NAME)

    file(GLOB template_top_level RELATIVE "${template_dir}/project" "${template_dir}/project/*")
    list(FILTER template_top_level EXCLUDE REGEX "^\\.")

    file(GLOB_RECURSE template_sources CONFIGURE_DEPENDS "${template_dir}/project/*")
    list(FILTER template_sources EXCLUDE REGEX "/project/(.*/)?\\.")

    set(template_zip "${TILKY_TEMPLATES_BUILD_DIR}/${template_id}.zip")
    add_custom_command(
            OUTPUT "${template_zip}"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${TILKY_TEMPLATES_BUILD_DIR}"
            COMMAND "${CMAKE_COMMAND}" -E rm -f "${template_zip}"
            COMMAND "${CMAKE_COMMAND}" -E tar cf "${template_zip}" --format=zip -- ${template_top_level}
            WORKING_DIRECTORY "${template_dir}/project"
            DEPENDS ${template_sources}
            COMMENT "Packing project template ${template_id}"
            VERBATIM
    )
    list(APPEND TILKY_TEMPLATE_FILES "${template_zip}")

    foreach(sidecar IN ITEMS "template.json;json" "thumbnail.png;png")
        list(GET sidecar 0 sidecar_source)
        list(GET sidecar 1 sidecar_extension)

        if(EXISTS "${template_dir}/${sidecar_source}")
            set(sidecar_output "${TILKY_TEMPLATES_BUILD_DIR}/${template_id}.${sidecar_extension}")
            add_custom_command(
                    OUTPUT "${sidecar_output}"
                    COMMAND "${CMAKE_COMMAND}" -E copy "${template_dir}/${sidecar_source}" "${sidecar_output}"
                    DEPENDS "${template_dir}/${sidecar_source}"
                    VERBATIM
            )
            list(APPEND TILKY_TEMPLATE_FILES "${sidecar_output}")
        endif()
    endforeach()
endforeach()

add_custom_target(Tilky_ProjectTemplates DEPENDS ${TILKY_TEMPLATE_FILES})

# Replaces <destination>/LauncherAssets/Templates with exactly the current
# templates, so a template deleted from Templates/ doesn't linger in builds.
function(tilky_append_template_copy_commands out_var destination_dir)
    set(commands ${${out_var}})
    list(APPEND commands
            COMMAND "${CMAKE_COMMAND}" -E rm -rf "${destination_dir}/LauncherAssets/Templates"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${destination_dir}/LauncherAssets/Templates"
    )
    if(TILKY_TEMPLATE_FILES)
        list(APPEND commands
                COMMAND "${CMAKE_COMMAND}" -E copy ${TILKY_TEMPLATE_FILES} "${destination_dir}/LauncherAssets/Templates"
        )
    endif()
    set(${out_var} ${commands} PARENT_SCOPE)
endfunction()

# ============================================================
# Launcher source list
# ============================================================

set(TILKY_LAUNCHER_SOURCES
        src/Launcher/LauncherApp.cpp
        src/Launcher/EngineVersionManager.cpp
        src/Launcher/ArchiveInstaller.cpp
        src/Launcher/SampleProjectManager.cpp
        src/Launcher/ProjectTemplates.cpp
        src/Launcher/OnlineTemplates.cpp
        src/Launcher/Sha256.cpp

        Headers/Launcher/LauncherApp.hpp
        Headers/Launcher/EngineVersionManager.hpp
        Headers/Launcher/ArchiveInstaller.hpp
        Headers/Launcher/SampleProjectManager.hpp
        Headers/Launcher/ProjectTemplates.hpp
        Headers/Launcher/OnlineTemplates.hpp
        Headers/Launcher/Sha256.hpp
        Headers/Launcher/NetworkSettings.hpp
        Headers/Runtime/Scripting/IScripting.hpp
)
# ============================================================
# Launcher core library
# ============================================================

add_library(Tilky_LauncherCore STATIC
        ${TILKY_LAUNCHER_SOURCES}
)

set_target_properties(Tilky_LauncherCore PROPERTIES CXX_SCAN_FOR_MODULES OFF)

target_include_directories(Tilky_LauncherCore PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(Tilky_LauncherCore PUBLIC
        SDL3::SDL3
        spdlog::spdlog
        SDL3::Headers
        $<IF:$<TARGET_EXISTS:SDL3_image::SDL3_image-shared>,SDL3_image::SDL3_image-shared,SDL3_image::SDL3_image-static>
        imgui
        Tilky_Project
        Tilky_Local
        nlohmann_json::nlohmann_json
        cpr::cpr
        MINIZIP::minizip-ng
)

target_compile_definitions(Tilky_LauncherCore PUBLIC
        TILKY_CONTENT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
)

tilky_configure_unity_build(Tilky_LauncherCore)

# ============================================================
# Windows icon
# ============================================================

set(TILKY_ICON_OBJECTS "")

if(WIN32)
    set(TILKY_ICON_PATH
            "${CMAKE_CURRENT_SOURCE_DIR}/LauncherAssets/Fox.ico"
    )

    if(NOT EXISTS "${TILKY_ICON_PATH}")
        message(FATAL_ERROR "Missing icon file: ${TILKY_ICON_PATH}")
    endif()

    set(TILKY_ICON_PATH_RC "${TILKY_ICON_PATH}")
    string(REPLACE "\\" "/" TILKY_ICON_PATH_RC "${TILKY_ICON_PATH_RC}")

    set(TILKY_GENERATED_ICON_RC
            "${CMAKE_CURRENT_BINARY_DIR}/TilkyIcon.generated.rc"
    )

    configure_file(
            "${CMAKE_CURRENT_SOURCE_DIR}/resources/TilkyIcon.rc.in"
            "${TILKY_GENERATED_ICON_RC}"
            @ONLY
    )

    # Recompile the resource whenever Fox.ico changes.
    set_source_files_properties(
            "${TILKY_GENERATED_ICON_RC}"
            PROPERTIES
            OBJECT_DEPENDS "${TILKY_ICON_PATH}"
    )

    add_library(Tilky_Icon OBJECT
            "${TILKY_GENERATED_ICON_RC}"
    )

    set(TILKY_ICON_OBJECTS
            $<TARGET_OBJECTS:Tilky_Icon>
    )
endif()

# ============================================================
# Shared engine executable configuration
# ============================================================

function(configure_tilky_engine_executable target_name)
    set_target_properties(${target_name} PROPERTIES CXX_SCAN_FOR_MODULES OFF)

    if(TILKY_ENABLE_LTO AND TILKY_IPO_ENABLED)
        set_target_properties(${target_name} PROPERTIES
                INTERPROCEDURAL_OPTIMIZATION_RELEASE ON
                INTERPROCEDURAL_OPTIMIZATION_MINSIZEREL ON
                INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO ON
        )
    endif()

    target_precompile_headers(${target_name} PRIVATE
            ${TILKY_ENGINE_PCH_HEADERS}
    )

    target_include_directories(${target_name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            src/Editor
            src/Editor/MapEditor
            src/Editor/UIEditor
    )

    target_link_libraries(${target_name} PRIVATE
            SDL3::SDL3
            SDL3::Headers
            spdlog::spdlog
            OpenAL::OpenAL
            $<IF:$<TARGET_EXISTS:SDL3_image::SDL3_image-shared>,SDL3_image::SDL3_image-shared,SDL3_image::SDL3_image-static>
            Freetype::Freetype
            glad
            tilky_midi_libs
            tilky_meshoptimizer
            Tilky_Project
            Tilky_Local
            nlohmann_json::nlohmann_json
            assimp::assimp
            Luau.VM
            Luau.Compiler
            Luau.CodeGen
            Vulkan::Headers
            volk::volk
            GPUOpen::VulkanMemoryAllocator
            vk-bootstrap::vk-bootstrap
            glslang::glslang
            glslang::glslang-default-resource-limits
            glslang::SPIRV
            Tilky_EmbeddedShaders
    )

    target_compile_definitions(${target_name} PRIVATE
            IMGUI_IMPL_VULKAN_USE_VOLK
            VK_NO_PROTOTYPES
    )

    target_compile_options(${target_name} PRIVATE
            $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CXX_COMPILER_ID:GNU,Clang>>:-msse2>

            # -g, not -g3: -g3 also stores every macro definition, which made
            # objects much larger and compiling and linking slower.
            $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CXX_COMPILER_ID:GNU,Clang>,$<CONFIG:Debug>>:-O0;-g>
            $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CXX_COMPILER_ID:GNU,Clang>,$<CONFIG:Release>>:-O3;-ffunction-sections;-fdata-sections>
            $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CXX_COMPILER_ID:GNU,Clang>,$<CONFIG:RelWithDebInfo>>:-O2;-g;-ffunction-sections;-fdata-sections>
            $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CXX_COMPILER_ID:GNU,Clang>,$<CONFIG:MinSizeRel>>:-Os;-ffunction-sections;-fdata-sections>

            $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CXX_COMPILER_ID:MSVC>,$<CONFIG:Release>>:/O2;/Gy>
            $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CXX_COMPILER_ID:MSVC>,$<CONFIG:RelWithDebInfo>>:/O2;/Zi;/Gy>
            $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CXX_COMPILER_ID:MSVC>,$<CONFIG:MinSizeRel>>:/O1;/Gy>
    )

    target_link_options(${target_name} PRIVATE
            $<$<AND:$<CXX_COMPILER_ID:GNU,Clang>,$<CONFIG:Release>>:-Wl,--gc-sections>
            $<$<AND:$<CXX_COMPILER_ID:GNU,Clang>,$<CONFIG:RelWithDebInfo>>:-Wl,--gc-sections>
            $<$<AND:$<CXX_COMPILER_ID:GNU,Clang>,$<CONFIG:MinSizeRel>>:-Wl,--gc-sections>

            $<$<AND:$<CXX_COMPILER_ID:MSVC>,$<CONFIG:Release>>:/OPT:REF;/OPT:ICF>
            $<$<AND:$<CXX_COMPILER_ID:MSVC>,$<CONFIG:RelWithDebInfo>>:/OPT:REF;/OPT:ICF>
            $<$<AND:$<CXX_COMPILER_ID:MSVC>,$<CONFIG:MinSizeRel>>:/OPT:REF;/OPT:ICF>
    )

    # ImGui is linked (and TILKY_USE_IMGUI set) per executable below: the
    # standalone game has none.

    # Header only here, so the Zone macros compile (to nothing without
    # TRACY_ENABLE). The client is linked into Tilky_Engine only below:
    # it opens a network port, which made exported games ask for network
    # access.
    if(EXISTS "${TRACY_DIR}/public/tracy/Tracy.hpp")
        target_include_directories(${target_name} PRIVATE "${TRACY_DIR}/public")
    endif()

    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
        find_path(SSE2NEON_INCLUDE_DIR
                NAMES sse2neon.h
                PATH_SUFFIXES sse2neon
                REQUIRED
        )

        target_include_directories(${target_name} PRIVATE ${SSE2NEON_INCLUDE_DIR})
    endif()

    tilky_configure_unity_build(${target_name})
endfunction()

# ============================================================
# Runtime objects shared by Tilky_Engine and Standalone
# (see "Shared and per-target runtime sources" above)
# ============================================================

if(TILKY_SHARE_RUNTIME_OBJECTS)
    add_library(Tilky_RuntimeCommon OBJECT
            ${TILKY_RUNTIME_COMMON_SOURCES}
    )

    configure_tilky_engine_executable(Tilky_RuntimeCommon)

    # ImGui headers only, for the types the shared editor-state sources
    # declare; nothing here calls ImGui (the game doesn't link it).
    target_include_directories(Tilky_RuntimeCommon PRIVATE
            $<TARGET_PROPERTY:imgui,INTERFACE_INCLUDE_DIRECTORIES>
            $<TARGET_PROPERTY:imgui_text_editor,INTERFACE_INCLUDE_DIRECTORIES>
    )
endif()

# ============================================================
# Unified executable entry points
# ============================================================

set_source_files_properties(
        "${TILKY_GENERATED_ENTRY}"
        PROPERTIES
        SKIP_PRECOMPILE_HEADERS ON
        SKIP_UNITY_BUILD_INCLUSION ON
)

set_source_files_properties(
        src/Launcher/LauncherMain.cpp
        PROPERTIES
        COMPILE_DEFINITIONS "SDL_MAIN_HANDLED;main=TilkyLauncherMain"
        SKIP_PRECOMPILE_HEADERS ON
        SKIP_UNITY_BUILD_INCLUSION ON
)

set_source_files_properties(
        src/EngineApp/EngineMain.cpp
        PROPERTIES
        COMPILE_DEFINITIONS "SDL_MAIN_HANDLED;main=TilkyEditorMain"
        SKIP_PRECOMPILE_HEADERS ON
        SKIP_UNITY_BUILD_INCLUSION ON
)

set_source_files_properties(
        Tools/TilkyExporter/TilkyExporter.cpp
        PROPERTIES
        COMPILE_DEFINITIONS "main=TilkyExporterMain"
        SKIP_PRECOMPILE_HEADERS ON
        SKIP_UNITY_BUILD_INCLUSION ON
)

set_source_files_properties(
        Tools/TilkyLocalise/TilkyLocalise.cpp
        PROPERTIES
        COMPILE_DEFINITIONS "main=TilkyLocaliseMain"
        SKIP_PRECOMPILE_HEADERS ON
        SKIP_UNITY_BUILD_INCLUSION ON
)

# Remove files left by the previous executable layout. These are not targets in
# this build and must not remain launchable beside the current binaries.
foreach(stale_executable
        Tilky_All
        Tilky_Exporter
        tilky_exporter
        tilky_localise
)
    file(REMOVE
            "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${stale_executable}${CMAKE_EXECUTABLE_SUFFIX}"
    )
endforeach()

# ============================================================
# Runnable 1: Tilky_Engine
# No arguments: launcher
# --project <project.tilky>: editor
# --export <project.tilky> <output> <Standalone>: exporter
# ============================================================

add_executable(Tilky_Engine
        "${TILKY_GENERATED_ENTRY}"
        src/Launcher/LauncherMain.cpp
        src/EngineApp/EngineMain.cpp
        Tools/TilkyExporter/TilkyExporter.cpp
        ${TILKY_ENGINE_SOURCES}
        ${TILKY_ICON_OBJECTS}
)

configure_tilky_engine_executable(Tilky_Engine)

if(TILKY_SHARE_RUNTIME_OBJECTS)
    target_link_libraries(Tilky_Engine PRIVATE Tilky_RuntimeCommon)
endif()

target_link_libraries(Tilky_Engine PRIVATE
        Tilky_LauncherCore
        imgui
        imgui_text_editor
        Luau.Analysis # the script editor's type checker
)

if(TILKY_USE_IMGUI)
    target_compile_definitions(Tilky_Engine PRIVATE TILKY_USE_IMGUI=1)
else()
    target_compile_definitions(Tilky_Engine PRIVATE TILKY_USE_IMGUI=0)
endif()

if(TARGET TracyClient AND TILKY_ENABLE_TRACY)
    target_link_libraries(Tilky_Engine PRIVATE TracyClient)
    target_compile_definitions(Tilky_Engine PRIVATE
            $<$<NOT:$<CONFIG:Release,MinSizeRel>>:TRACY_ENABLE>
    )
endif()

target_compile_definitions(Tilky_Engine PRIVATE
        TILKY_EDITOR=1
)

# ============================================================
# Header index (for the IDE only, never built)
#
# CLion analyses a header only when some compiled source includes it. Listing
# the header in a target isn't enough, so a new header had no highlighting or
# autocomplete until its first #include. This source includes every project
# header, with the editor's compile flags, so each one always has a context.
# New headers are picked up when CMake reloads.
# ============================================================

file(GLOB_RECURSE TILKY_INDEXED_HEADERS CONFIGURE_DEPENDS
        RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/Headers/*.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/Headers/*.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
)

set(TILKY_HEADER_INDEX_CONTENT "// Generated by CMakeLists.txt (Tilky_HeaderIndex). Do not edit.\n")
foreach(header IN LISTS TILKY_INDEXED_HEADERS)
    string(APPEND TILKY_HEADER_INDEX_CONTENT "#include \"${header}\"\n")
endforeach()

set(TILKY_GENERATED_HEADER_INDEX "${TILKY_GENERATED_DIR}/HeaderIndex.generated.cpp")

# Only rewrites the file when the list changed.
file(CONFIGURE OUTPUT "${TILKY_GENERATED_HEADER_INDEX}"
        CONTENT "${TILKY_HEADER_INDEX_CONTENT}"
        @ONLY
)

add_library(Tilky_HeaderIndex OBJECT EXCLUDE_FROM_ALL
        "${TILKY_GENERATED_HEADER_INDEX}"
)

configure_tilky_engine_executable(Tilky_HeaderIndex)

target_link_libraries(Tilky_HeaderIndex PRIVATE
        Tilky_LauncherCore
        imgui
        imgui_text_editor
        Luau.Analysis
)

target_compile_definitions(Tilky_HeaderIndex PRIVATE
        TILKY_EDITOR=1
        TILKY_USE_IMGUI=$<BOOL:${TILKY_USE_IMGUI}>
)

# ============================================================
# Separate launcher executable
# ============================================================

set(TILKY_LAUNCHER_OUTPUT_DIR
        "${CMAKE_BINARY_DIR}/LauncherBuild"
)

add_executable(Tilky_Launcher
        "${TILKY_GENERATED_LAUNCHER_MAIN}"
        ${TILKY_ICON_OBJECTS}
)

set_target_properties(Tilky_Launcher PROPERTIES
        CXX_SCAN_FOR_MODULES OFF
        OUTPUT_NAME "Tilky_Launcher"
        RUNTIME_OUTPUT_DIRECTORY "${TILKY_LAUNCHER_OUTPUT_DIR}"
        WIN32_EXECUTABLE "$<CONFIG:Release>"
)

target_include_directories(Tilky_Launcher PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(Tilky_Launcher PRIVATE
        Tilky_LauncherCore
)

target_compile_definitions(Tilky_Launcher PRIVATE
        TILKY_LAUNCHER=1
)

tilky_configure_unity_build(Tilky_Launcher)

# The launcher offers the templates bundled next to it (see
# ProjectTemplates.hpp), so a launcher run straight from the build has them too.
set(TILKY_LAUNCHER_TEMPLATE_COMMANDS "")
tilky_append_template_copy_commands(TILKY_LAUNCHER_TEMPLATE_COMMANDS "${TILKY_LAUNCHER_OUTPUT_DIR}")
add_custom_target(Tilky_LauncherTemplates
        ${TILKY_LAUNCHER_TEMPLATE_COMMANDS}
        COMMENT "Copying project templates next to the launcher"
        VERBATIM
)
add_dependencies(Tilky_LauncherTemplates Tilky_ProjectTemplates)
add_dependencies(Tilky_Launcher Tilky_LauncherTemplates)

# ============================================================
# Launcher-only package
# ============================================================

if(NOT DEFINED VCPKG_INSTALLED_DIR)
    message(FATAL_ERROR "VCPKG_INSTALLED_DIR is not defined")
endif()

if(NOT DEFINED VCPKG_TARGET_TRIPLET)
    message(FATAL_ERROR "VCPKG_TARGET_TRIPLET is not defined")
endif()

set(TILKY_LAUNCHER_PACKAGE_DIR
        "${CMAKE_BINARY_DIR}/Launcher Only"
)

set(TILKY_LAUNCHER_VCPKG_ROOT
        "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}"
)

get_filename_component(
        TILKY_LAUNCHER_MINGW_BIN_DIR
        "${CMAKE_CXX_COMPILER}"
        DIRECTORY
)

set(TILKY_LAUNCHER_PACKAGE_COMMANDS
        COMMAND "${CMAKE_COMMAND}" -E rm -rf
        "${TILKY_LAUNCHER_PACKAGE_DIR}"

        COMMAND "${CMAKE_COMMAND}" -E make_directory
        "${TILKY_LAUNCHER_PACKAGE_DIR}"

        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:Tilky_Launcher>"
        "${TILKY_LAUNCHER_PACKAGE_DIR}/Tilky_Launcher${CMAKE_EXECUTABLE_SUFFIX}"
)

# Copy release DLLs first. Some dependencies only exist here. Windows only:
# on Linux and macOS vcpkg links statically, and its bin folder holds only
# command-line tools (some of them symlinks, which the copy fails on).
if(WIN32)
    list(APPEND TILKY_LAUNCHER_PACKAGE_COMMANDS
            COMMAND "${CMAKE_COMMAND}" -E copy_directory_if_different
            "${TILKY_LAUNCHER_VCPKG_ROOT}/bin"
            "${TILKY_LAUNCHER_PACKAGE_DIR}"
    )
endif()

# Debug DLLs overwrite matching release DLLs and add debug-only names such as
# libpng16d.dll and libzlibd1.dll.
if(WIN32 AND TILKY_BUILD_TYPE_UPPER STREQUAL "DEBUG")
    list(APPEND TILKY_LAUNCHER_PACKAGE_COMMANDS
            COMMAND "${CMAKE_COMMAND}" -E copy_directory_if_different
            "${TILKY_LAUNCHER_VCPKG_ROOT}/debug/bin"
            "${TILKY_LAUNCHER_PACKAGE_DIR}"
    )
endif()

# Launcher assets.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/LauncherAssets")
    list(APPEND TILKY_LAUNCHER_PACKAGE_COMMANDS
            COMMAND "${CMAKE_COMMAND}" -E copy_directory_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/LauncherAssets"
            "${TILKY_LAUNCHER_PACKAGE_DIR}/LauncherAssets"
    )
endif()

foreach(engine_asset_subdirectory
        Local
        Fonts
        AutoComplete
        Midi
)
    if(EXISTS
            "${CMAKE_CURRENT_SOURCE_DIR}/EngineAssets/${engine_asset_subdirectory}")
        list(APPEND TILKY_LAUNCHER_PACKAGE_COMMANDS
                COMMAND "${CMAKE_COMMAND}" -E copy_directory_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/EngineAssets/${engine_asset_subdirectory}"
                "${TILKY_LAUNCHER_PACKAGE_DIR}/EngineAssets/${engine_asset_subdirectory}"
        )
    endif()
endforeach()

tilky_append_template_copy_commands(TILKY_LAUNCHER_PACKAGE_COMMANDS "${TILKY_LAUNCHER_PACKAGE_DIR}")

# MinGW runtime.
if(MINGW)
    foreach(runtime_dll
            libstdc++-6.dll
            libgcc_s_seh-1.dll
            libwinpthread-1.dll
    )
        if(EXISTS "${TILKY_LAUNCHER_MINGW_BIN_DIR}/${runtime_dll}")
            list(APPEND TILKY_LAUNCHER_PACKAGE_COMMANDS
                    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${TILKY_LAUNCHER_MINGW_BIN_DIR}/${runtime_dll}"
                    "${TILKY_LAUNCHER_PACKAGE_DIR}"
            )
        else()
            message(FATAL_ERROR
                    "Missing MinGW runtime DLL: "
                    "${TILKY_LAUNCHER_MINGW_BIN_DIR}/${runtime_dll}"
            )
        endif()
    endforeach()
endif()

add_custom_target(Launcher_Only
        ${TILKY_LAUNCHER_PACKAGE_COMMANDS}

        COMMAND "${CMAKE_COMMAND}" -E echo
        "Launcher package created at: ${TILKY_LAUNCHER_PACKAGE_DIR}"

        DEPENDS
        Tilky_Launcher
        Tilky_ProjectTemplates

        COMMENT "Building self-contained Tilky launcher package"
        VERBATIM
)

set_target_properties(Launcher_Only PROPERTIES
        PROJECT_LABEL "Launcher Only"
)

# ============================================================
# Runnable 2: Standalone
# Copied into exported projects by the integrated exporter.
# ============================================================

add_executable(Tilky_Standalone
        src/Standalone/StandaloneMain.cpp
        ${TILKY_PER_TARGET_RUNTIME_SOURCES}
        ${TILKY_ICON_OBJECTS}
)

set_target_properties(Tilky_Standalone PROPERTIES
        CXX_SCAN_FOR_MODULES OFF
        OUTPUT_NAME "Standalone"
)

configure_tilky_engine_executable(Tilky_Standalone)

if(TILKY_SHARE_RUNTIME_OBJECTS)
    target_link_libraries(Tilky_Standalone PRIVATE Tilky_RuntimeCommon)
endif()

# No ImGui in the standalone game: it never draws any, so the library
# isn't linked. Only its headers are visible, for the editor-state types
# the shared editor sources (EditorState, EditorSaveLoad) declare.
target_compile_definitions(Tilky_Standalone PRIVATE
        TILKY_STANDALONE=1
        TILKY_USE_IMGUI=0
)

target_include_directories(Tilky_Standalone PRIVATE
        $<TARGET_PROPERTY:imgui,INTERFACE_INCLUDE_DIRECTORIES>
        $<TARGET_PROPERTY:imgui_text_editor,INTERFACE_INCLUDE_DIRECTORIES>
)

# Building Tilky_Engine builds Standalone too (the exporter copies it). With
# Ninja only Tilky_Engine's link waits for it: add_dependencies would also
# hold back every Tilky_Engine compile until Standalone was linked.
if(CMAKE_GENERATOR MATCHES "Ninja")
    set_property(TARGET Tilky_Engine APPEND PROPERTY LINK_DEPENDS
            "$<TARGET_FILE:Tilky_Standalone>"
    )
else()
    add_dependencies(Tilky_Engine Tilky_Standalone)
endif()

# Build group only. It does not create or launch an executable.
add_custom_target(Tilky_All)
add_dependencies(Tilky_All
        Tilky_Engine
        Tilky_Standalone
)

# ============================================================
# Runtime assets
# ============================================================

set(TILKY_RUNTIME_ASSET_DIRS
        EngineAssets
        LauncherAssets
        Fonts
        Textures
)

set(TILKY_RUNTIME_ASSET_COPY_COMMANDS "")

foreach(asset_dir IN LISTS TILKY_RUNTIME_ASSET_DIRS)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${asset_dir}")
        list(APPEND TILKY_RUNTIME_ASSET_COPY_COMMANDS
                COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/${asset_dir}"
                "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${asset_dir}"
        )
    else()
        message(STATUS "Skipping missing runtime asset folder: ${asset_dir}")
    endif()
endforeach()

tilky_append_template_copy_commands(TILKY_RUNTIME_ASSET_COPY_COMMANDS "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")

add_custom_target(Tilky_RuntimeAssets
        ${TILKY_RUNTIME_ASSET_COPY_COMMANDS}
        COMMENT "Updating Tilky runtime assets"
        VERBATIM
)
add_dependencies(Tilky_RuntimeAssets Tilky_ProjectTemplates)

add_dependencies(Tilky_Engine Tilky_RuntimeAssets)
add_dependencies(Tilky_Standalone Tilky_RuntimeAssets)


# ============================================================
# Runtime DLL deployment
#
# vcpkg's automatic app-local step previously copied SDL3_image.dll without
# all of its codec dependencies. Tilky therefore deploys every DLL from the
# matching vcpkg runtime folders:
#
#   Debug:   release bin first, then debug/bin over it
#   Release: release bin only
#
# Copying release first in Debug is intentional. Some ports only provide a
# release-named runtime DLL, while debug-specific DLLs must take precedence
# when both folders contain the same filename.
# ============================================================

if(WIN32)
    if(NOT DEFINED VCPKG_INSTALLED_DIR OR VCPKG_INSTALLED_DIR STREQUAL "")
        message(FATAL_ERROR
                "VCPKG_INSTALLED_DIR is unavailable. Configure CMake with the vcpkg toolchain file."
        )
    endif()

    if(NOT DEFINED VCPKG_TARGET_TRIPLET OR VCPKG_TARGET_TRIPLET STREQUAL "")
        message(FATAL_ERROR
                "VCPKG_TARGET_TRIPLET is unavailable. Configure CMake with the vcpkg toolchain file."
        )
    endif()

    set(TILKY_VCPKG_TRIPLET_ROOT
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}"
    )

    set(TILKY_VCPKG_RELEASE_BIN
            "${TILKY_VCPKG_TRIPLET_ROOT}/bin"
    )

    set(TILKY_VCPKG_DEBUG_BIN
            "${TILKY_VCPKG_TRIPLET_ROOT}/debug/bin"
    )

    if(NOT IS_DIRECTORY "${TILKY_VCPKG_RELEASE_BIN}")
        message(FATAL_ERROR
                "Missing vcpkg runtime directory: ${TILKY_VCPKG_RELEASE_BIN}"
        )
    endif()

    if(MINGW)
        get_filename_component(TILKY_MINGW_BIN_DIR
                "${CMAKE_CXX_COMPILER}"
                DIRECTORY
        )
    else()
        set(TILKY_MINGW_BIN_DIR "")
    endif()

    set(TILKY_DEPLOY_RUNTIME_SCRIPT
            "${CMAKE_CURRENT_BINARY_DIR}/Generated/DeployRuntimeDlls.cmake"
    )

    file(MAKE_DIRECTORY
            "${CMAKE_CURRENT_BINARY_DIR}/Generated"
    )

    file(WRITE "${TILKY_DEPLOY_RUNTIME_SCRIPT}" [=[
if(NOT DEFINED TILKY_DESTINATION_DIR OR TILKY_DESTINATION_DIR STREQUAL "")
    message(FATAL_ERROR "TILKY_DESTINATION_DIR was not provided")
endif()

file(MAKE_DIRECTORY "${TILKY_DESTINATION_DIR}")

# The final DLL set first, then one copy per DLL that's missing or differs
# (by content, like copy_if_different), all in this process. Release DLLs are the fallback set; in Debug, debug
# DLLs replace same-named release ones, and the MinGW runtime comes last.
# Copying each DLL once also stops a Debug build from overwriting every
# shared name twice (release, then debug) on every link.
set(runtime_dll_names "")

function(tilky_collect_dll_directory source_directory)
    if("${source_directory}" STREQUAL "")
        return()
    endif()

    if(NOT IS_DIRECTORY "${source_directory}")
        message(FATAL_ERROR "Runtime DLL directory does not exist: ${source_directory}")
    endif()

    file(GLOB runtime_dlls
            LIST_DIRECTORIES FALSE
            "${source_directory}/*.dll"
    )

    foreach(runtime_dll IN LISTS runtime_dlls)
        get_filename_component(runtime_dll_name "${runtime_dll}" NAME)
        list(APPEND runtime_dll_names "${runtime_dll_name}")
        set("runtime_dll_source_${runtime_dll_name}" "${runtime_dll}" PARENT_SCOPE)
    endforeach()

    set(runtime_dll_names "${runtime_dll_names}" PARENT_SCOPE)
endfunction()

tilky_collect_dll_directory("${TILKY_RELEASE_RUNTIME_DIR}")
tilky_collect_dll_directory("${TILKY_DEBUG_RUNTIME_DIR}")

if(DEFINED TILKY_MINGW_RUNTIME_DIR
        AND NOT TILKY_MINGW_RUNTIME_DIR STREQUAL "")
    foreach(mingw_runtime_dll
            libstdc++-6.dll
            libgcc_s_seh-1.dll
            libwinpthread-1.dll
    )
        set(mingw_runtime_path
                "${TILKY_MINGW_RUNTIME_DIR}/${mingw_runtime_dll}"
        )

        if(NOT EXISTS "${mingw_runtime_path}")
            message(FATAL_ERROR
                    "Missing MinGW runtime DLL: ${mingw_runtime_path}"
            )
        endif()

        list(APPEND runtime_dll_names "${mingw_runtime_dll}")
        set("runtime_dll_source_${mingw_runtime_dll}" "${mingw_runtime_path}")
    endforeach()
endif()

list(REMOVE_DUPLICATES runtime_dll_names)

# What was last deployed here: "name|source|source size|source time|copy time"
# per DLL. A DLL whose line still matches is up to date without reading it.
set(manifest "${TILKY_DESTINATION_DIR}/.tilky_deployed_dlls")
set(manifest_lines "")

if(EXISTS "${manifest}")
    file(STRINGS "${manifest}" manifest_lines)
endif()

set(new_manifest_lines "")

foreach(runtime_dll_name IN LISTS runtime_dll_names)
    set(source "${runtime_dll_source_${runtime_dll_name}}")
    set(destination "${TILKY_DESTINATION_DIR}/${runtime_dll_name}")

    file(SIZE "${source}" source_size)
    file(TIMESTAMP "${source}" source_time "%s" UTC)
    set(up_to_date FALSE)

    if(EXISTS "${destination}")
        file(TIMESTAMP "${destination}" destination_time "%s" UTC)
        set(entry "${runtime_dll_name}|${source}|${source_size}|${source_time}|${destination_time}")

        if(entry IN_LIST manifest_lines)
            set(up_to_date TRUE)
        else()
            # Never rewrite a DLL that's already identical: a running engine
            # or game keeps its DLLs locked.
            file(SIZE "${destination}" destination_size)

            if(source_size EQUAL destination_size)
                file(SHA256 "${source}" source_hash)
                file(SHA256 "${destination}" destination_hash)

                if(source_hash STREQUAL destination_hash)
                    set(up_to_date TRUE)
                endif()
            endif()
        endif()
    endif()

    if(NOT up_to_date)
        file(COPY_FILE "${source}" "${destination}" RESULT copy_result)

        if(NOT copy_result EQUAL 0)
            # Standalone's copy can overlap Tilky_Engine's compiles, and
            # MinGW's cc1plus loads some DLLs (libzstd.dll) from its working
            # directory, the build folder. Tilky_Engine's copy, after its
            # link, copies the same DLLs here, so Standalone's leaves it.
            if(TILKY_LOCKED_DLL_IS_WARNING AND EXISTS "${destination}")
                message(WARNING "Runtime DLL in use, left for Tilky_Engine's deploy: ${destination}")
                continue()
            endif()

            message(FATAL_ERROR "Failed to deploy runtime DLL ${source}: ${copy_result}")
        endif()
    endif()

    file(TIMESTAMP "${destination}" destination_time "%s" UTC)
    list(APPEND new_manifest_lines "${runtime_dll_name}|${source}|${source_size}|${source_time}|${destination_time}")
endforeach()

list(JOIN new_manifest_lines "\n" new_manifest)
file(WRITE "${manifest}.tmp" "${new_manifest}\n")
file(RENAME "${manifest}.tmp" "${manifest}")
]=])

    function(tilky_deploy_runtime_dlls target_name)
        if(NOT TARGET ${target_name})
            message(FATAL_ERROR
                    "tilky_deploy_runtime_dlls called for missing target: ${target_name}"
            )
        endif()

        # See the locked-DLL note in the script: only Standalone's copy,
        # which Tilky_Engine's repeats, may skip a DLL that's in use.
        if(target_name STREQUAL "Tilky_Standalone" AND CMAKE_GENERATOR MATCHES "Ninja")
            set(locked_dll_is_warning ON)
        else()
            set(locked_dll_is_warning OFF)
        endif()

        add_custom_command(TARGET ${target_name} POST_BUILD
                COMMAND "${CMAKE_COMMAND}"
                "-DTILKY_DESTINATION_DIR=$<TARGET_FILE_DIR:${target_name}>"
                "-DTILKY_RELEASE_RUNTIME_DIR=${TILKY_VCPKG_RELEASE_BIN}"
                "-DTILKY_DEBUG_RUNTIME_DIR=$<$<CONFIG:Debug>:${TILKY_VCPKG_DEBUG_BIN}>"
                "-DTILKY_MINGW_RUNTIME_DIR=${TILKY_MINGW_BIN_DIR}"
                "-DTILKY_LOCKED_DLL_IS_WARNING=${locked_dll_is_warning}"
                -P "${TILKY_DEPLOY_RUNTIME_SCRIPT}"
                COMMENT "Deploying complete runtime DLL set for ${target_name}"
                VERBATIM
        )
    endfunction()

    tilky_deploy_runtime_dlls(Tilky_Engine)
    tilky_deploy_runtime_dlls(Tilky_Standalone)
endif()

# macOS: MoltenVK (found above) beside each executable.
if(APPLE)
    foreach(target_name Tilky_Engine Tilky_Standalone)
        add_custom_command(TARGET ${target_name} POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${TILKY_MOLTENVK_DYLIB}"
                "$<TARGET_FILE_DIR:${target_name}>/libMoltenVK.dylib"
                COMMENT "Copying MoltenVK for ${target_name}"
                VERBATIM
        )
    endforeach()
endif()

# ============================================================
# Hide the console window of exported games on Windows
# ============================================================

# In every configuration: the exported game is whichever Standalone.exe the
# engine was built with. Tilky_Engine keeps its console.
if(WIN32)
    set_target_properties(Tilky_Standalone PROPERTIES
            WIN32_EXECUTABLE ON
    )
endif()

# ============================================================
# Engine-version package
#
# Build this target from release-msys2 and upload/archive the generated folder:
#
#   cmake --build <release build directory> --target Tilky_EngineVersionPackage
#
# The launcher should extract that folder into:
#
#   Documents/Tilky Engine/EngineVersions/<version>
# ============================================================

set(TILKY_ENGINE_VERSION
        "${PROJECT_VERSION}"
        CACHE STRING
        "Version folder name used by Tilky_EngineVersionPackage"
)

# Stamped into every Data.pak: a switchable pack only plays in a runtime of
# the same engine version (release CI passes -DTILKY_ENGINE_VERSION=<tag>).
set_source_files_properties(src/Engine/AssetFS.cpp PROPERTIES
        COMPILE_DEFINITIONS "TILKY_ENGINE_VERSION_STRING=\"${TILKY_ENGINE_VERSION}\"")

set(TILKY_ENGINE_VERSION_STAGE_DIR
        "${CMAKE_BINARY_DIR}/EngineVersions/${TILKY_ENGINE_VERSION}"
        CACHE PATH
        "Staging directory for a complete installable Tilky engine version"
)

set(TILKY_ENGINE_VERSION_ASSET_COMMANDS "")

foreach(asset_dir IN LISTS TILKY_RUNTIME_ASSET_DIRS)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${asset_dir}")
        list(APPEND TILKY_ENGINE_VERSION_ASSET_COMMANDS
                COMMAND "${CMAKE_COMMAND}" -E copy_directory_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/${asset_dir}"
                "${TILKY_ENGINE_VERSION_STAGE_DIR}/${asset_dir}"
        )
    endif()
endforeach()

tilky_append_template_copy_commands(TILKY_ENGINE_VERSION_ASSET_COMMANDS "${TILKY_ENGINE_VERSION_STAGE_DIR}")

if(APPLE)
    list(APPEND TILKY_ENGINE_VERSION_ASSET_COMMANDS
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${TILKY_MOLTENVK_DYLIB}"
            "${TILKY_ENGINE_VERSION_STAGE_DIR}/libMoltenVK.dylib"
    )
endif()

# Windows deploys vcpkg's DLLs into the package; elsewhere vcpkg links
# statically, so there's nothing to deploy.
set(TILKY_ENGINE_VERSION_DLL_COMMANDS "")
if(WIN32)
    list(APPEND TILKY_ENGINE_VERSION_DLL_COMMANDS
            COMMAND "${CMAKE_COMMAND}"
            "-DTILKY_DESTINATION_DIR=${TILKY_ENGINE_VERSION_STAGE_DIR}"
            "-DTILKY_RELEASE_RUNTIME_DIR=${TILKY_VCPKG_RELEASE_BIN}"
            "-DTILKY_DEBUG_RUNTIME_DIR=$<$<CONFIG:Debug>:${TILKY_VCPKG_DEBUG_BIN}>"
            "-DTILKY_MINGW_RUNTIME_DIR=${TILKY_MINGW_BIN_DIR}"
            -P "${TILKY_DEPLOY_RUNTIME_SCRIPT}"
    )
endif()

add_custom_target(Tilky_EngineVersionPackage
        COMMAND "${CMAKE_COMMAND}" -E rm -rf
        "${TILKY_ENGINE_VERSION_STAGE_DIR}"

        COMMAND "${CMAKE_COMMAND}" -E make_directory
        "${TILKY_ENGINE_VERSION_STAGE_DIR}"

        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:Tilky_Engine>"
        "${TILKY_ENGINE_VERSION_STAGE_DIR}/Tilky_Engine${CMAKE_EXECUTABLE_SUFFIX}"

        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "$<TARGET_FILE:Tilky_Standalone>"
        "${TILKY_ENGINE_VERSION_STAGE_DIR}/Standalone${CMAKE_EXECUTABLE_SUFFIX}"

        ${TILKY_ENGINE_VERSION_ASSET_COMMANDS}

        ${TILKY_ENGINE_VERSION_DLL_COMMANDS}

        DEPENDS
        Tilky_Engine
        Tilky_Standalone
        Tilky_RuntimeAssets

        COMMENT
        "Staging complete engine version ${TILKY_ENGINE_VERSION} at ${TILKY_ENGINE_VERSION_STAGE_DIR}"

        VERBATIM
)