# Gears3-Native - started from the rexglue project template (`rexglue init`, 2026-10-21), laid out like Gears2-Native:
# four layers, each its own library; a layer only sees its own and lower layers' headers.
#   layer 0  Xbox 360 GPU core + game-free tools: Gears 2's src/layer0_xenos, shared (GN_LAYER0_HOME below)
#   layer 1  (not yet)          D3D library profile - Gears 3 is XDK 20500 (Gears 2: 7645), to be written
#   layer 2  src/layer2_ue3    Unreal Engine 3 (launch command line)
#   layer 3  src/layer3_gow3   Gears of War 3 (the executable, game patches)
# Third-party pieces (FLIP's stb_image_write, DXC headers/DLLs, Catch2) are used read-only from Gears 2's third_party
# folder (GN_THIRD_PARTY, set by tools/build.ps1), as agreed with the Gears 2 chat.
cmake_minimum_required(VERSION 3.25)
project(gow3 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_FIND_PACKAGE_NO_PACKAGE_REGISTRY ON)
set(GN_THIRD_PARTY "${CMAKE_SOURCE_DIR}/../Gears2-Native/third_party" CACHE PATH "Gears 2's third_party folder (read-only)")
# The shared renderer (layer 0): built from GN_LAYER0_HOME/src/layer0_xenos and its tests from GN_LAYER0_HOME/tests.
# Since Gears 2's afef446 ("One shared renderer", 2026-10-22) both games build ONE copy, Gears 2's, read-only from
# here; renderer changes go to the Gears 2 chat as patches (patches/to-gears2). This folder's own old copy of src/layer0_xenos
# was deleted in job 114 (Shagg 21:55). Override with -DGN_LAYER0_HOME=<folder>.
if(NOT DEFINED GN_LAYER0_HOME)
    set(GN_LAYER0_HOME "${CMAKE_SOURCE_DIR}/../Gears2-Native")
endif()
if(NOT DEFINED GN_G2_DIR)
    set(GN_G2_DIR "${GN_LAYER0_HOME}")
endif()
set(GN_LAYER0_DIR "${GN_LAYER0_HOME}/src/layer0_xenos")
set(GN_LAYER0_TESTS "${GN_LAYER0_HOME}/tests")
message(STATUS "Gears3-Native: layer 0 (renderer) from ${GN_LAYER0_DIR}")

# SDK boilerplate copied from the template's generated/rexglue.cmake (generated/ is never committed).
set(GN_GAME gow3)
# Gears 3: Title Update 6 is the only version built (0.6.6, Shagg 20 Nov: "There should be NO DISC VERSION, only TU
# versions"); a build folder that cached "base" is moved to tu6. Read by the shared cmake/rexglue.cmake.
set(GN_GAME_VERSION "tu6" CACHE STRING "Game version: tu6 (Title Update 6) - the only one" FORCE)
set(GN_GEN_DIR generated/tu6)
set(GN_MANIFEST gow3_manifest_tu6.toml)
include(${GN_LAYER0_HOME}/cmake/rexglue.cmake)  # ONE copy (Gears 2's), shared by all four games

# Layer 0: Xbox 360 GPU core and game-free developer tooling (the shared copy in Gears2-Native).
file(GLOB GN_LAYER0_SOURCES CONFIGURE_DEPENDS ${GN_LAYER0_DIR}/*.cpp ${GN_LAYER0_DIR}/renderer/*.cpp ${GN_LAYER0_DIR}/ui/*.cpp ${GN_LAYER0_DIR}/ui/input/*.cpp ${GN_LAYER0_DIR}/devtools/*.cpp)
# The vendor-SDK wrappers are added below only when their SDK is there (job 052).
list(FILTER GN_LAYER0_SOURCES EXCLUDE REGEX "(dlss|fsr)_upscaler\\.cpp$")
# Linux port: the Windows-only developer tools are replaced by devtools/linux_devtools.cpp (and the other way round)
if(WIN32)
    list(FILTER GN_LAYER0_SOURCES EXCLUDE REGEX "devtools/linux_devtools\\.cpp$")
else()
    list(FILTER GN_LAYER0_SOURCES EXCLUDE REGEX "devtools/(crash_report|save_watch|system_report)\\.cpp$")
endif()
add_library(gn_layer0_xenos STATIC ${GN_LAYER0_SOURCES})
target_include_directories(gn_layer0_xenos PUBLIC ${GN_LAYER0_DIR}/include)
include(${GN_LAYER0_HOME}/cmake/gn_translator_id.cmake)  # 0.7.0: the DXBC store keyed by the translator
gn_translator_id(gn_layer0_xenos ${GN_LAYER0_DIR})
include(${GN_LAYER0_HOME}/cmake/spirv_opt.cmake)  # 0.6.1: SPIRV-Tools' optimiser for the Vulkan shader path
gn_add_spirv_opt(gn_layer0_xenos ${GN_THIRD_PARTY})
include(${GN_LAYER0_HOME}/cmake/fsr_linux.cmake)  # COGBox-linux: AMD FSR 3.1 on Linux
gn_add_fsr_linux(gn_layer0_xenos ${GN_THIRD_PARTY} ${GN_LAYER0_DIR})
target_include_directories(gn_layer0_xenos PRIVATE ${GN_THIRD_PARTY}/flip/src/cpp/tool)
if(NOT WIN32)  # Linux port: stb_image / stb_image_write (public domain), as in Gears 2
    target_include_directories(gn_layer0_xenos PRIVATE ${GN_THIRD_PARTY}/stb)
endif()
target_link_libraries(gn_layer0_xenos PUBLIC rex::runtime)
set(GN_DEPS_THIRD_PARTY ${GN_THIRD_PARTY})
include(${GN_LAYER0_HOME}/cmake/gn_deps.cmake)   # GN_DXC_DIR, GN_AGILITY_DIR (0.4.9)
target_include_directories(gn_layer0_xenos PRIVATE ${GN_DXC_DIR}/inc)
if(WIN32)
    target_link_libraries(gn_layer0_xenos PRIVATE dbghelp d3d12 dxgi dxguid ole32)
endif()
# Vulkan backend (Gears 2's notes/68), as Gears 2's CMakeLists.txt: the SDK's Vulkan headers include renderdoc_app.h
# (rex::runtime doesn't pass that folder on), and our backend needs Vulkan headers - a Khronos release in Gears 2's
# third_party (newest first), else the SDK tree's copy; without either it builds its null stub. The SDK install must
# be a Vulkan-ON one (job 125's snapshot) for --gow2_renderer_api=vulkan to do anything.
if(TARGET rex::renderdoc)
    target_link_libraries(gn_layer0_xenos PRIVATE rex::renderdoc)
endif()
file(GLOB GN_VK_HEADER_DIRS LIST_DIRECTORIES true ${GN_THIRD_PARTY}/vulkan-headers-v1.4.*)
list(SORT GN_VK_HEADER_DIRS COMPARE NATURAL ORDER DESCENDING)
set(GN_VULKAN_HEADERS "")
foreach(gn_d ${GN_VK_HEADER_DIRS} ${GN_THIRD_PARTY}/rexglue-sdk/thirdparty/vulkan-headers)
    if(NOT GN_VULKAN_HEADERS AND EXISTS ${gn_d}/include/vulkan/vulkan_core.h)
        set(GN_VULKAN_HEADERS ${gn_d}/include)
    endif()
endforeach()
if(GN_VULKAN_HEADERS)
    message(STATUS "Gears3-Native: Vulkan headers ${GN_VULKAN_HEADERS}")
    target_include_directories(gn_layer0_xenos PRIVATE ${GN_VULKAN_HEADERS})
    target_compile_definitions(gn_layer0_xenos PRIVATE GN_HAVE_VULKAN_HEADERS=1)
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(gn_layer0_xenos PRIVATE -ffp-contract=off)
elseif(MSVC)
    target_compile_options(gn_layer0_xenos PRIVATE /fp:precise)
endif()
rexglue_apply_target_settings(gn_layer0_xenos)

# Layer 2: Unreal Engine 3.
add_library(gn_layer2_ue3 STATIC ${GN_LAYER0_HOME}/src/layer2_ue3/launch_command_line.cpp  # shared (--ue3_launch)
            ${GN_LAYER0_HOME}/src/layer2_ue3/config_bundle.cpp  # shared
            src/layer2_ue3/config_install.cpp src/layer2_ue3/package_patch.cpp src/layer2_ue3/lzx.cpp
            ${GN_LAYER0_HOME}/src/layer2_ue3/mod_extras.cpp  # shared with Gears 2 (defaults: gears3, mod chapters on)
            src/layer2_ue3/objects.cpp src/layer2_ue3/script_input.cpp
            src/layer2_ue3/modcore/modcore.cpp
            src/layer2_ue3/playlist_names.cpp)
target_include_directories(gn_layer2_ue3 PUBLIC src/layer2_ue3/include)
# The shared layer 2 headers (ue3/console.h, chat.h, name_tags.h...): ONE copy, in GN_LAYER0_HOME. Listed after this
# game's own folder, so a header this game still keeps its own copy of (objects.h, launch.h...) is found first.
target_include_directories(gn_layer2_ue3 PUBLIC ${GN_LAYER0_HOME}/src/layer2_ue3/include)
# The freeze watchdog: ONE copy (ue3/freeze_watchdog.h); layer 3 freeze_watchdog.cpp keeps only this game's option.
target_sources(gn_layer2_ue3 PRIVATE ${GN_LAYER0_HOME}/src/layer2_ue3/freeze_watchdog.cpp)
# The frame-rate probe (--fps_probe, --kismet_min_delay): ONE copy (ue3/fps_probe.h); layer 3 keeps the options.
target_sources(gn_layer2_ue3 PRIVATE ${GN_LAYER0_HOME}/src/layer2_ue3/fps_probe.cpp)
# modcore (MIT, from KiltedKernel's Gears 3 port): mod.ini rules, config fragments, bare-file mods (ue3/mod_extras.h)
target_include_directories(gn_layer2_ue3 PRIVATE src/layer2_ue3)
target_link_libraries(gn_layer2_ue3 PUBLIC gn_layer0_xenos)
rexglue_apply_target_settings(gn_layer2_ue3)
# notes/78 chapter recipes: Gears 2's package shader reader (patch 0068, game-free UE3 code that already reads Gears 3's
# package layout) and its LZX decoder, built from GN_LAYER0_HOME like layer 0. (The source-level include folder below is
# now also on the whole target, after this game's own folder: a header this game still has its own copy of wins.)
target_sources(gn_layer2_ue3 PRIVATE ${GN_LAYER0_HOME}/src/layer2_ue3/shader_prebuild.cpp
    ${GN_LAYER0_HOME}/src/layer2_ue3/prebuild_lzx.cpp
    ${GN_LAYER0_HOME}/src/layer2_ue3/package_exports.cpp  # GitHub #153
    ${GN_LAYER0_HOME}/src/layer2_ue3/main_menu_exit.cpp
    ${GN_LAYER0_HOME}/src/layer2_ue3/tick_log.cpp  # --gow3_tick_log (shared with Gears 2 / Judgment)
    ${GN_LAYER0_HOME}/src/layer2_ue3/console.cpp)  # GitHub #264: shared with Gears 2 (--gow2_cheats); was ours
set_source_files_properties(${GN_LAYER0_HOME}/src/layer2_ue3/shader_prebuild.cpp
    ${GN_LAYER0_HOME}/src/layer2_ue3/prebuild_lzx.cpp ${GN_LAYER0_HOME}/src/layer2_ue3/package_exports.cpp
    ${GN_LAYER0_HOME}/src/layer2_ue3/main_menu_exit.cpp ${GN_LAYER0_HOME}/src/layer2_ue3/tick_log.cpp
    ${GN_LAYER0_HOME}/src/layer2_ue3/console.cpp PROPERTIES
    INCLUDE_DIRECTORIES ${GN_LAYER0_HOME}/src/layer2_ue3/include)
# GitHub #353: the shared name tags, with this game's own ue3/ headers (its objects.h: Gears 3's ue3::obj).
target_sources(gn_layer2_ue3 PRIVATE ${GN_LAYER0_HOME}/src/layer2_ue3/name_tags.cpp)
set_source_files_properties(${GN_LAYER0_HOME}/src/layer2_ue3/name_tags.cpp PROPERTIES COMPILE_DEFINITIONS GN_UE3_OBJECTS_GOW3=1)
set_source_files_properties(${GN_LAYER0_HOME}/src/layer2_ue3/fps_probe.cpp PROPERTIES COMPILE_DEFINITIONS GN_UE3_OBJECTS_GOW3=1)   # GitHub #556: its own ue3::obj has no Layout
target_sources(gn_layer2_ue3 PRIVATE ${GN_LAYER0_HOME}/src/layer2_ue3/chat.cpp)  # in-match chat
set_source_files_properties(${GN_LAYER0_HOME}/src/layer2_ue3/chat.cpp PROPERTIES COMPILE_DEFINITIONS GN_UE3_OBJECTS_GOW3=1)

# Layer 3: Gears of War 3 (the executable).
set(GOW3_SOURCES
    src/layer3_gow3/main.cpp
    src/layer3_gow3/game_patches.cpp
    src/layer3_gow3/extras.cpp
    src/layer3_gow3/mouse_look.cpp
    src/layer3_gow3/main_menu_exit.cpp
    src/layer3_gow3/horde_bot_characters.cpp
    src/layer3_gow3/four_players.cpp  # GitHub #403: 3 / 4 local players (--ue3_four_local_players)
    src/layer3_gow3/versus_bots.cpp  # GitHub #544: Versus bots per team (--ue3_bots_*)
    src/layer3_gow3/horde_open_session.cpp  # GitHub #558: public Horde keeps its slots (--gow3_horde_open_session)
    src/layer3_gow3/explosion_shake.cpp  # explosions without the camera shake (--gow3_no_explosion_shake)
    src/layer3_gow3/mod_chapters.cpp
    src/layer3_gow3/squad_catch_up.cpp
    src/layer3_gow3/kismet_trace.cpp
    src/layer3_gow3/fps_probe.cpp  # GitHub #414: --fps_probe, --kismet_min_delay
    src/layer3_gow3/freeze_watchdog.cpp  # 23 Nov: --gow3_freeze_watchdog_seconds (developer)
    src/layer3_gow3/prop_log.cpp
    src/layer3_gow3/checkpoint_stream.cpp
    src/layer3_gow3/unlocks.cpp
    src/layer3_gow3/adaptive_triggers.cpp  # GitHub #245 (needs SDK patch 98)
    src/layer3_gow3/first_person.cpp  # --gow3_first_person (experimental first-person camera)
)
if(WIN32)
    # GitHub #355: the game's own window / taskbar icon (res/gow3.rc; SDL takes the exe's first icon)
    enable_language(RC)
    add_executable(gow3 WIN32 ${GOW3_SOURCES} res/gow3.rc)
else()
    add_executable(gow3 ${GOW3_SOURCES})
endif()
# 27 Nov (profiling): a link map beside the exe, so a --gow2_profile list ("gow3.exe+RVA") can be named offline. Build
# folder only - the packager copies the exe, never the map.
if(WIN32 AND CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
    target_link_options(gow3 PRIVATE "LINKER:/MAP:$<TARGET_FILE_DIR:gow3>/gow3.map")
endif()
target_include_directories(gow3 PRIVATE src/layer3_gow3)
target_link_libraries(gow3 PRIVATE gn_layer2_ue3)
# 0.2.0 (GitHub #9): DirectX 12 Agility SDK - D3D12Core.dll in <exe>\D3D12\, chosen by agility.cpp's exports, so
# Shader Model 6.6 works on Windows 10's older Direct3D 12 runtime too.
if(WIN32 AND EXISTS ${GN_AGILITY_DIR}/build/native/bin/x64/D3D12Core.dll)
    target_sources(gow3 PRIVATE ${GN_LAYER0_DIR}/agility/agility.cpp)
    target_compile_definitions(gow3 PRIVATE GN_AGILITY_SDK_VERSION=${GN_AGILITY_SDK_VERSION})
    add_custom_command(TARGET gow3 POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:gow3>/D3D12
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${GN_AGILITY_DIR}/build/native/bin/x64/D3D12Core.dll $<TARGET_FILE_DIR:gow3>/D3D12
        COMMENT "Copying the Agility SDK's D3D12Core.dll to D3D12\\ next to gow3.exe")
else()
    message(WARNING "gow3: no Agility SDK in third_party/agility-sdk - Windows 10 can't run the D3D12 renderer")
endif()
# Title Update 6 build (notes/24, tools\build.ps1 -Tu6): layer 3 picks the TU6 data addresses (gow3_addresses.h).
if(GN_GAME_VERSION STREQUAL "tu6")
    target_compile_definitions(gow3 PRIVATE GOW3_TU6=1)
endif()
# GPU_PLUGINS xenos: the SDK's Xenos GPU emulation, the reference our renderer is compared with (developer builds).
rexglue_setup_target(gow3 GPU_PLUGINS xenos)
add_custom_command(TARGET gow3 POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:gow3>/licenses
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${GN_G2_DIR}/cogbox/licenses/PsychoV35-LICENSE.txt $<TARGET_FILE_DIR:gow3>/licenses/PsychoV35-LICENSE.txt
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${GN_G2_DIR}/cogbox/licenses/RenoDX-Grading-LICENSE.txt $<TARGET_FILE_DIR:gow3>/licenses/RenoDX-Grading-LICENSE.txt
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${GN_G2_DIR}/assets/glyphs $<TARGET_FILE_DIR:gow3>/assets/glyphs
    COMMENT "Copying the licenses and assets/glyphs next to gow3")
if(WIN32)  # Linux port: DXC comes from libdxcompiler.so at run time
    add_custom_command(TARGET gow3 POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${GN_DXC_DIR}/bin/x64/dxcompiler.dll ${GN_DXC_DIR}/bin/x64/dxil.dll $<TARGET_FILE_DIR:gow3>
        COMMENT "Copying dxcompiler.dll and dxil.dll next to gow3.exe")
endif()

# Low input lag (Gears 2 patches 0135 / 0136): NVIDIA Reflex through NVAPI and AMD Anti-Lag 2 (header-only), built in
# when Gears 2's third_party has them (read-only, never committed) - the same block as Gears 2's CMakeLists. Their code
# is layer 0's latency_reflex.cpp (picked up by the glob; needs rex/frame_hooks.h = SDK patch 35).
set(GN_NVAPI_DIR ${GN_THIRD_PARTY}/nvapi)
set(GN_NVAPI_FOUND OFF)
if(WIN32 AND EXISTS ${GN_NVAPI_DIR}/nvapi.h AND EXISTS ${GN_NVAPI_DIR}/amd64/nvapi64.lib)
    set(GN_NVAPI_FOUND ON)
endif()
# NVIDIA DLSS frame generation through Streamline (renderer/dlss_framegen.cpp, --gow2_frame_generation=dlss,
# experimental): the few public Streamline 2.14.16 headers it needs are vendored in src/layer0_xenos/third_party/streamline (MIT);
# there is no library to link - sl.interposer.dll is loaded at run time when the player has put NVIDIA's DLLs next to
# the exe (never copied by the build). OFF builds keep the same file with empty functions.
option(GN_WITH_STREAMLINE "Build NVIDIA DLSS frame generation (Streamline, loaded at run time) in" ${WIN32})
message(STATUS "Gears3-Native: NVIDIA DLSS frame generation (Streamline) ${GN_WITH_STREAMLINE}")
if(GN_WITH_STREAMLINE AND WIN32)
    target_compile_definitions(gn_layer0_xenos PRIVATE GN_HAVE_STREAMLINE)
    target_include_directories(gn_layer0_xenos PRIVATE ${GN_LAYER0_DIR}/third_party/streamline/include)
endif()
option(GN_WITH_REFLEX "Build NVIDIA Reflex in (needs Gears 2's third_party/nvapi)" ${GN_NVAPI_FOUND})
set(GN_AL2_DIR ${GN_THIRD_PARTY}/antilag2-sdk)
set(GN_AL2_FOUND OFF)
if(WIN32 AND EXISTS ${GN_AL2_DIR}/ffx_antilag2_dx12.h)
    set(GN_AL2_FOUND ON)
endif()
option(GN_WITH_ANTILAG2 "Build AMD Anti-Lag 2 in (needs Gears 2's third_party/antilag2-sdk)" ${GN_AL2_FOUND})
message(STATUS "Gears3-Native: NVIDIA Reflex ${GN_WITH_REFLEX} (NVAPI found: ${GN_NVAPI_FOUND}), AMD Anti-Lag 2 ${GN_WITH_ANTILAG2} (SDK found: ${GN_AL2_FOUND})")
if(GN_WITH_REFLEX AND GN_NVAPI_FOUND)
    target_compile_definitions(gn_layer0_xenos PRIVATE GN_WITH_REFLEX)
    target_include_directories(gn_layer0_xenos PRIVATE ${GN_NVAPI_DIR})
    target_link_libraries(gn_layer0_xenos PRIVATE ${GN_NVAPI_DIR}/amd64/nvapi64.lib)
endif()
if(GN_WITH_ANTILAG2 AND GN_AL2_FOUND)
    target_compile_definitions(gn_layer0_xenos PRIVATE GN_WITH_ANTILAG2)
    target_include_directories(gn_layer0_xenos PRIVATE ${GN_AL2_DIR})
endif()

# Upscalers (job 052, from Gears 2 notes/64 and notes/65): DLSS and FSR are built in when their SDKs are in
# Gears 2's third_party folder (read-only, never committed). GN_WITH_DLSS / GN_WITH_FSR switch one off.
set(GN_DLSS_DIR ${GN_THIRD_PARTY}/dlss-sdk)
set(GN_FFX_DIR ${GN_THIRD_PARTY}/fidelityfx-sdk/Kits/FidelityFX CACHE PATH "AMD FSR SDK Kits/FidelityFX folder (fsr049: -DGN_FFX_DIR=... builds against another copy)")
set(GN_DLSS_FOUND OFF)
if(WIN32 AND EXISTS ${GN_DLSS_DIR}/include/nvsdk_ngx.h AND EXISTS ${GN_DLSS_DIR}/lib/Windows_x86_64/x64/nvsdk_ngx_d.lib)
    set(GN_DLSS_FOUND ON)
endif()
set(GN_FFX_FOUND OFF)
if(WIN32 AND EXISTS ${GN_FFX_DIR}/api/include/ffx_api.h AND EXISTS ${GN_FFX_DIR}/signedbin/amd_fidelityfx_loader_dx12.dll)
    set(GN_FFX_FOUND ON)
endif()
option(GN_WITH_DLSS "Build NVIDIA DLSS in (needs Gears 2's third_party/dlss-sdk)" ${GN_DLSS_FOUND})
option(GN_WITH_FSR "Build AMD FSR in (needs Gears 2's third_party/fidelityfx-sdk)" ${GN_FFX_FOUND})
message(STATUS "Gears3-Native: upscalers - DLSS ${GN_WITH_DLSS} (SDK found: ${GN_DLSS_FOUND}), FSR ${GN_WITH_FSR} (SDK found: ${GN_FFX_FOUND})")
if(GN_WITH_DLSS AND GN_DLSS_FOUND)
    target_sources(gn_layer0_xenos PRIVATE ${GN_LAYER0_DIR}/renderer/dlss_upscaler.cpp)
    target_compile_definitions(gn_layer0_xenos PRIVATE GN_HAVE_DLSS)
    target_include_directories(gn_layer0_xenos PRIVATE ${GN_DLSS_DIR}/include)
    target_link_libraries(gn_layer0_xenos PRIVATE ${GN_DLSS_DIR}/lib/Windows_x86_64/x64/nvsdk_ngx_d.lib)
    add_custom_command(TARGET gow3 POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${GN_DLSS_DIR}/lib/Windows_x86_64/rel/nvngx_dlss.dll $<TARGET_FILE_DIR:gow3>
        COMMENT "Copying nvngx_dlss.dll next to gow3.exe")
endif()
if(GN_WITH_FSR AND GN_FFX_FOUND)
    target_sources(gn_layer0_xenos PRIVATE ${GN_LAYER0_DIR}/renderer/fsr_upscaler.cpp)
    target_compile_definitions(gn_layer0_xenos PRIVATE GN_HAVE_FSR)
    target_include_directories(gn_layer0_xenos PRIVATE ${GN_FFX_DIR}/api/include ${GN_FFX_DIR}/upscalers/include
        ${GN_FFX_DIR}/framegeneration/include)  # Gears 2 patch 0146: AMD FSR frame generation
    # ffx_api_loader.h is written for MSBuild (it checks _WINDOWS). frame_generation.cpp comes in through the glob above.
    set_source_files_properties(${GN_LAYER0_DIR}/renderer/fsr_upscaler.cpp ${GN_LAYER0_DIR}/renderer/frame_generation.cpp
        ${GN_LAYER0_DIR}/renderer/frame_generation_vk.cpp
        PROPERTIES COMPILE_DEFINITIONS _WINDOWS)
    # Notes/83: AMD FSR frame generation on Vulkan - AMD's Vulkan loader and frame-generation DLLs, when the SDK has them.
    if(EXISTS ${GN_FFX_DIR}/signedbin/amd_fidelityfx_loader_vk.dll AND EXISTS ${GN_FFX_DIR}/signedbin/amd_fidelityfx_framegeneration_vk.dll)
        add_custom_command(TARGET gow3 POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${GN_FFX_DIR}/signedbin/amd_fidelityfx_loader_vk.dll
                ${GN_FFX_DIR}/signedbin/amd_fidelityfx_framegeneration_vk.dll $<TARGET_FILE_DIR:gow3>
            COMMENT "Copying the FidelityFX Vulkan loader and frame-generation DLLs next to gow3.exe")
    endif()
    # fsr049: AMD FSR SDK 2.4's Vulkan upscaler (FSR 4.1 / 3.1 on the Vulkan renderer).
    if(EXISTS ${GN_FFX_DIR}/signedbin/amd_fidelityfx_loader_vk.dll AND EXISTS ${GN_FFX_DIR}/signedbin/amd_fidelityfx_upscaler_vk.dll)
        add_custom_command(TARGET gow3 POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${GN_FFX_DIR}/signedbin/amd_fidelityfx_loader_vk.dll
                ${GN_FFX_DIR}/signedbin/amd_fidelityfx_upscaler_vk.dll $<TARGET_FILE_DIR:gow3>
            COMMENT "Copying the FidelityFX Vulkan loader and upscaler DLLs next to gow3.exe")
    endif()
    add_custom_command(TARGET gow3 POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${GN_FFX_DIR}/signedbin/amd_fidelityfx_loader_dx12.dll
            ${GN_FFX_DIR}/signedbin/amd_fidelityfx_upscaler_dx12.dll
            ${GN_FFX_DIR}/signedbin/amd_fidelityfx_framegeneration_dx12.dll $<TARGET_FILE_DIR:gow3>
        COMMENT "Copying the FidelityFX loader, upscaler and frame-generation DLLs next to gow3.exe")
endif()

# Profile-guided optimisation (job 143, Shagg 14:20 "You need to set up PGO"; method = Gears 2 patches 0159-0161, mails
# 135500 / 141500). GN_PGO=gen builds execution counters into the recompiled game code and ours; layer 0's
# --gow2_pgo_dump_frame=N (shared shadow_renderer.cpp, patch 0159) writes them to LLVM_PROFILE_FILE at swap N, because the
# harness closes the game. GN_PGO=use builds with the merged profile GN_PGO_PROFILE. irgen / iruse = the IR-level kind.
# With no GN_PGO given, a build is a normal build (0.6.4; below); GN_PGO=use with no GN_PGO_PROFILE uses
# out\pgo\gow3-<base|tu6>.profdata (a training job puts it there). The profile is made from game runs, so it stays in out\ and is never committed. Read from the environment
# like Gears 2 (not written to the cache), so a build without it set is the default.
set(GN_PGO "" CACHE STRING "Profile-guided optimisation: empty/auto, off, gen, use, irgen or iruse")
set(GN_PGO_PROFILE "" CACHE FILEPATH "Merged .profdata for GN_PGO=use / iruse")
if(DEFINED ENV{GN_PGO})
    set(GN_PGO "$ENV{GN_PGO}")
endif()
if(DEFINED ENV{GN_PGO_PROFILE})
    set(GN_PGO_PROFILE "$ENV{GN_PGO_PROFILE}")
endif()
# 0.6.4 (Shagg 16 Nov: "We can just do PGO off" - the stored profiles are from 25 Oct, before AVX2 and patch 110, and job
# 1936's PGO-off Gears 3 ran faster than job 1925's with the profile): no GN_PGO given = a normal build. The next profiles
# are to be trained after the move to the latest rexglue. GN_PGO=use with no GN_PGO_PROFILE takes the stored one (new in 0.6.4).
if(GN_PGO STREQUAL "" OR GN_PGO STREQUAL "auto")
    set(GN_PGO "off")
    message(STATUS "Gears3-Native: PGO off (the default; GN_PGO=use for a profile-guided build)")
endif()
if((GN_PGO STREQUAL "use" OR GN_PGO STREQUAL "iruse") AND GN_PGO_PROFILE STREQUAL "")
    set(gn_pgo_stored "${CMAKE_SOURCE_DIR}/out/pgo/gow3-${GN_GAME_VERSION}.profdata")
    if(EXISTS "${gn_pgo_stored}")
        set(GN_PGO_PROFILE "${gn_pgo_stored}")
    endif()
endif()
# 0.6.4 (Shagg: "I want to move to the AVX2 only"): the CPU level, the same as Gears 2's GN_CPU_ARCH block.
# x86-64-v2 (SSE4.2) is the default since 0.7.0 (v3 = AVX2 / FMA / BMI2 in 0.6.4-0.6.9); empty = the default. Multiply-adds
# are never fused (-ffp-contract=off), as the PowerPC code keeps them separate. cpu_check.cpp (patch 0134, from the
# shared layer 0) is built for the plain baseline so it can show its message on an older CPU, and is told the level;
# the launcher reads the same 'gn_cpu_level=' text from the exe.
# 0.7.0 (Shagg 29 Nov: "build the non-AVX2 compatibility within our current 0.7.0 ... one download"): x86-64-v2 (SSE4.2 / POPCNT,
# every x64 CPU since about 2009) is the default for all four games; b2397r measured v2 within 3% of v3 in all four.
set(GN_CPU_ARCH "x86-64-v2" CACHE STRING "CPU level for our code and the recompiled code: x86-64-v2 (default, SSE4.2), x86-64-v3 (AVX2) or x86-64 (baseline)")
if(DEFINED ENV{GN_CPU_ARCH})  # a queue job's choice
    set(GN_CPU_ARCH "$ENV{GN_CPU_ARCH}")
endif()
if(GN_CPU_ARCH STREQUAL "")
    set(GN_CPU_ARCH "x86-64-v2")
endif()
message(STATUS "Gears3-Native: CPU level '${GN_CPU_ARCH}'")
foreach(gn_t gow3_recomp gow3 gn_layer0_xenos gn_layer2_ue3)
    if(TARGET ${gn_t})
        target_compile_options(${gn_t} PRIVATE -march=${GN_CPU_ARCH} -ffp-contract=off)
    endif()
endforeach()
set_source_files_properties(${GN_LAYER0_DIR}/devtools/cpu_check.cpp PROPERTIES
    COMPILE_OPTIONS "-march=x86-64" COMPILE_DEFINITIONS "GN_CPU_LEVEL=\"${GN_CPU_ARCH}\"")
set(gn_pgo_targets gow3_recomp gow3 gn_layer0_xenos gn_layer2_ue3)
set(gn_pgo_gen_flag -fprofile-instr-generate)
set(gn_pgo_use_flag -fprofile-instr-use)
if(GN_PGO STREQUAL "irgen" OR GN_PGO STREQUAL "iruse")
    set(gn_pgo_gen_flag -fprofile-generate)
    set(gn_pgo_use_flag -fprofile-use)
endif()
if(GN_PGO STREQUAL "gen" OR GN_PGO STREQUAL "irgen")
    foreach(gn_t ${gn_pgo_targets})
        if(TARGET ${gn_t})
            target_compile_options(${gn_t} PRIVATE ${gn_pgo_gen_flag})
        endif()
    endforeach()
    target_compile_definitions(gn_layer0_xenos PRIVATE GN_PGO_GEN=1)
    # clang++ links the profile runtime itself.
    target_link_options(gn_layer0_xenos PUBLIC ${gn_pgo_gen_flag})
    target_link_options(gow3 PRIVATE ${gn_pgo_gen_flag})
    message(STATUS "Gears3-Native: PGO training build (execution counters, ${gn_pgo_gen_flag})")
elseif(GN_PGO STREQUAL "use" OR GN_PGO STREQUAL "iruse")
    if(NOT EXISTS "${GN_PGO_PROFILE}")
        message(FATAL_ERROR "GN_PGO=${GN_PGO}: profile '${GN_PGO_PROFILE}' not found (with no GN_PGO_PROFILE, the stored out/pgo profile is used when it exists)")
    endif()
    # The profile's hash on the command line, so sccache never reuses an object built with an older profile.
    file(MD5 "${GN_PGO_PROFILE}" gn_pgo_md5)
    foreach(gn_t ${gn_pgo_targets})
        if(TARGET ${gn_t})
            target_compile_definitions(${gn_t} PRIVATE GN_PGO_PROFILE_MD5=${gn_pgo_md5})
            target_compile_options(${gn_t} PRIVATE "${gn_pgo_use_flag}=${GN_PGO_PROFILE}" -Wno-profile-instr-unprofiled
                -Wno-profile-instr-out-of-date -Wno-profile-instr-missing -Wno-backend-plugin)
        endif()
    endforeach()
    message(STATUS "Gears3-Native: PGO optimised build (${gn_pgo_use_flag}, profile ${GN_PGO_PROFILE}, md5 ${gn_pgo_md5})")
else()
    message(STATUS "Gears3-Native: PGO off")
endif()

# Unit tests (game-free, Gears 2's layer 0 tests).
option(GN_BUILD_TESTS "Build the unit tests" ON)
if(GN_BUILD_TESTS)
    add_subdirectory(${GN_THIRD_PARTY}/catch2 catch2 EXCLUDE_FROM_ALL)
    add_executable(gn_tests
        ${GN_LAYER0_TESTS}/layer0_formats_test.cpp
        ${GN_LAYER0_TESTS}/layer0_renderer_core_test.cpp
        ${GN_LAYER0_TESTS}/layer0_pipeline_state_test.cpp
        ${GN_LAYER0_TESTS}/layer0_transfer_words_test.cpp
        ${GN_LAYER0_TESTS}/layer0_queries_test.cpp
        ${GN_LAYER0_TESTS}/layer0_colour_formats_test.cpp
        ${GN_LAYER0_TESTS}/layer0_pm4_test.cpp
        ${GN_LAYER0_DIR}/pm4.cpp
        ${GN_LAYER0_TESTS}/layer0_display_gamma_test.cpp
        ${GN_LAYER0_DIR}/display_gamma.cpp
        ${GN_LAYER0_TESTS}/layer0_texture_pack_test.cpp
        ${GN_LAYER0_DIR}/renderer/texture_pack.cpp
        tests/modcore_campaigns_test.cpp
        src/layer2_ue3/modcore/modcore.cpp
        tests/layer3_split_vertical_test.cpp
        tests/layer3_split_package_patch_test.cpp
        tests/layer3_pause_package_patch_test.cpp
        tests/layer3_scope_subtitle_test.cpp   # GitHub #420: zoom overlay, subtitles
        src/layer2_ue3/package_patch.cpp
        src/layer2_ue3/lzx.cpp
        tests/playlist_names_test.cpp
        src/layer2_ue3/playlist_names.cpp
        ${GN_LAYER0_HOME}/src/layer2_ue3/config_bundle.cpp)
    target_include_directories(gn_tests PRIVATE ${GN_LAYER0_DIR}/include ${GN_LAYER0_TESTS} src/layer2_ue3 src/layer2_ue3/include
        ${GN_LAYER0_HOME}/src/layer2_ue3/include)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(gn_tests PRIVATE -ffp-contract=off)
    elseif(MSVC)
        target_compile_options(gn_tests PRIVATE /fp:precise)
    endif()
    target_link_libraries(gn_tests PRIVATE Catch2::Catch2WithMain)
    # The renderer backends themselves (layer 0's library, as the game links it): GitHub #146.
    if(WIN32)
        add_executable(gn_backend_tests ${GN_LAYER0_TESTS}/layer0_d3d12_set_textures_test.cpp ${GN_LAYER0_TESTS}/layer0_social_ingame_test.cpp ${GN_LAYER0_TESTS}/layer0_guide_button_test.cpp)
        target_link_libraries(gn_backend_tests PRIVATE gn_layer0_xenos Catch2::Catch2WithMain)
        rexglue_apply_target_settings(gn_backend_tests)
    endif()
endif()

# Game-free shader tools (Gears 2 S3.2 / S3.3 + Gears 3 census).
add_executable(gn_census tools/gn_census.cpp ${GN_LAYER0_DIR}/ucode.cpp)
target_include_directories(gn_census PRIVATE ${GN_LAYER0_DIR}/include)
add_executable(gn_hlsl_check ${GN_LAYER0_HOME}/tools/gn_hlsl_check.cpp ${GN_LAYER0_DIR}/ucode.cpp ${GN_LAYER0_DIR}/hlsl.cpp)
target_include_directories(gn_hlsl_check PRIVATE ${GN_LAYER0_DIR}/include)

# 0.6.6: Intel's upscaler DLLs are no longer built in or shipped. A build folder made before that still holds the
# copies an older build put there; the packager refuses a folder that has them, so every build removes them.
add_custom_command(TARGET gow3 POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E rm -f $<TARGET_FILE_DIR:gow3>/libxess.dll $<TARGET_FILE_DIR:gow3>/libxess_fg.dll $<TARGET_FILE_DIR:gow3>/libxell.dll
    COMMENT "Removing leftover Intel upscaler DLLs from the build folder")
