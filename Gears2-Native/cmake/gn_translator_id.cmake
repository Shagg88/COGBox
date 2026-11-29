# 0.7.0: the DXBC store (renderer/shader_cache.cpp) is keyed by the TRANSLATOR, not by the executable. It used to take the
# exe's size and write time, so every new exe - every update, even one that changed no shader code - threw away every
# player's stored translations and made the next first play cold again. The key is now a hash of every source the
# translation depends on (the ucode decoder, both translators, the shader cache's options and store format, the xenos
# headers, the SDK's DXBC assembler) and the compiler, made at BUILD time: a change to any of them changes the key by
# itself, so a stale translation can never be used, and an update that leaves them alone keeps the store.
function(gn_translator_id target layer0_dir)
    file(GLOB _gn_tid_headers CONFIGURE_DEPENDS ${layer0_dir}/include/xenos/*.h ${layer0_dir}/include/xenos/renderer/*.h)
    set(_gn_tid_files
        ${layer0_dir}/ucode.cpp ${layer0_dir}/hlsl.cpp ${layer0_dir}/dxbc_gen.cpp ${layer0_dir}/dxbc_spirv.cpp
        ${layer0_dir}/renderer/shader_cache.cpp ${_gn_tid_headers})
    get_target_property(_gn_tid_inc rex::runtime INTERFACE_INCLUDE_DIRECTORIES)
    set(_gn_tid_asm "")
    foreach(_d IN LISTS _gn_tid_inc)
        if(NOT _gn_tid_asm AND EXISTS "${_d}/rex/graphics/format/dxbc.h")
            set(_gn_tid_asm "${_d}/rex/graphics/format/dxbc.h")
        endif()
    endforeach()
    if(_gn_tid_asm)
        list(APPEND _gn_tid_files ${_gn_tid_asm})
    else()
        message(WARNING "gn_translator_id: the SDK's rex/graphics/format/dxbc.h was not found in rex::runtime's include folders - "
                        "the translator key uses the SDK version only (${rexglue_VERSION})")
    endif()
    set(_gn_tid_dir ${CMAKE_CURRENT_BINARY_DIR}/gn_generated)
    set(_gn_tid_out ${_gn_tid_dir}/xenos/translator_id.h)
    set(_gn_tid_list ${_gn_tid_dir}/translator_id_files.txt)
    # Review: the compiler / SDK tag is in the list file too, and the list is written only when it changed - a CMake
    # re-run then leaves it alone, so the header is not remade and shader_cache.cpp not recompiled for nothing.
    set(_gn_tid_tag "${CMAKE_CXX_COMPILER_ID}-${CMAKE_CXX_COMPILER_VERSION}-sdk${rexglue_VERSION}")
    string(REPLACE ";" "\n" _gn_tid_text "${_gn_tid_files}")
    file(CONFIGURE OUTPUT ${_gn_tid_list} CONTENT "# ${_gn_tid_tag}\n${_gn_tid_text}\n" @ONLY)
    add_custom_command(OUTPUT ${_gn_tid_out}
        COMMAND ${CMAKE_COMMAND} -DLIST=${_gn_tid_list} -DOUT=${_gn_tid_out}
                -DEXTRA=${_gn_tid_tag}
                -P ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/gn_translator_id_script.cmake
        DEPENDS ${_gn_tid_files} ${_gn_tid_list} ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/gn_translator_id_script.cmake
        COMMENT "Translator identity for the DXBC store"
        VERBATIM)
    target_sources(${target} PRIVATE ${_gn_tid_out})
    target_include_directories(${target} PRIVATE ${_gn_tid_dir})
endfunction()
