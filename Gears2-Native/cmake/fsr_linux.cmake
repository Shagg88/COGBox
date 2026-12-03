# COGBox-linux: gn_add_fsr_linux(<layer 0 target> <third_party folder> <layer 0 source folder>): AMD FSR 3.1 on the
# Linux build (renderer/fsr_upscaler_linux.cpp, GN_HAVE_FSR_LINUX). It needs only the ffx-api headers of AMD's
# FidelityFX SDK v1.1.4 (MIT) in <third_party>/fidelityfx-sdk-1.1.4/ffx-api/include (linux/ffx_linux/build.sh puts them
# there, with libamd_fidelityfx_vk.so); the library itself is loaded at run time from the game's lib folder. Without
# the headers the build goes on as before (no FSR on Linux).
function(gn_add_fsr_linux tgt third_party layer0_dir)
  if(WIN32)
    return()
  endif()
  set(_inc "${third_party}/fidelityfx-sdk-1.1.4/ffx-api/include/ffx_api")
  if(NOT EXISTS "${_inc}/ffx_api.h" OR NOT EXISTS "${_inc}/vk/ffx_api_vk.h")
    message(STATUS "AMD FSR 3.1 for Linux: NOT built (no ${_inc}; linux/ffx_linux/build.sh)")
    return()
  endif()
  target_sources(${tgt} PRIVATE "${layer0_dir}/renderer/fsr_upscaler_linux.cpp")
  target_compile_definitions(${tgt} PRIVATE GN_HAVE_FSR_LINUX)
  target_include_directories(${tgt} PRIVATE "${_inc}")
  message(STATUS "AMD FSR 3.1 for Linux: built in (ffx-api headers from FidelityFX SDK 1.1.4)")
endfunction()
