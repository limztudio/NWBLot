include_guard(GLOBAL)

function(nwb_resolve_target_output_name target config output_var)
    string(TOUPPER "${config}" _nwb_config_upper)
    get_target_property(_nwb_output_name ${target} "OUTPUT_NAME_${_nwb_config_upper}")
    if(NOT _nwb_output_name)
        get_target_property(_nwb_output_name ${target} OUTPUT_NAME)
    endif()
    if(NOT _nwb_output_name)
        set(_nwb_output_name "${target}")
    endif()

    set(${output_var} "${_nwb_output_name}" PARENT_SCOPE)
endfunction()

function(nwb_apply_debug_symbols target)
    if(NOT WIN32)
        return()
    endif()

    get_target_property(_nwb_target_type ${target} TYPE)

    if(NWB_COMPILER_FRONTEND_MSVC)
        set_target_properties(${target} PROPERTIES MSVC_DEBUG_INFORMATION_FORMAT ProgramDatabase)

        foreach(_nwb_config IN LISTS NWB_BUILD_CONFIGURATIONS)
            string(TOUPPER "${_nwb_config}" _nwb_config_upper)
            nwb_resolve_target_output_name(${target} "${_nwb_config}" _nwb_config_output_name)
            set_target_properties(${target} PROPERTIES "COMPILE_PDB_OUTPUT_DIRECTORY_${_nwb_config_upper}" "${NWB_OUTPUT_ROOT}/${_nwb_config}")

            if(_nwb_target_type STREQUAL "STATIC_LIBRARY")
                set_target_properties(${target} PROPERTIES "COMPILE_PDB_NAME_${_nwb_config_upper}" "${_nwb_config_output_name}")
            else()
                set_target_properties(${target} PROPERTIES "COMPILE_PDB_NAME_${_nwb_config_upper}" "${_nwb_config_output_name}_compile")
            endif()
        endforeach()
    elseif(NWB_COMPILER_IS_CLANG_GNU)
        target_compile_options(${target} PRIVATE -gcodeview)
    endif()

    if(_nwb_target_type STREQUAL "EXECUTABLE" OR _nwb_target_type STREQUAL "SHARED_LIBRARY" OR _nwb_target_type STREQUAL "MODULE_LIBRARY")
        foreach(_nwb_config IN LISTS NWB_BUILD_CONFIGURATIONS)
            string(TOUPPER "${_nwb_config}" _nwb_config_upper)
            nwb_resolve_target_output_name(${target} "${_nwb_config}" _nwb_config_output_name)
            set_target_properties(${target} PROPERTIES "PDB_OUTPUT_DIRECTORY_${_nwb_config_upper}" "${NWB_OUTPUT_ROOT}/${_nwb_config}" "PDB_NAME_${_nwb_config_upper}" "${_nwb_config_output_name}")
        endforeach()

        if(NWB_COMPILER_IS_CLANG_GNU)
            target_link_options(${target} PRIVATE LINKER:/DEBUG)
        endif()
    endif()
endfunction()

function(nwb_configure_optimization)
    if(NWB_COMPILER_FRONTEND_MSVC)
        add_compile_options($<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<CONFIG:dbg>>:/Od> $<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<CONFIG:opt>>:/O2> $<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<CONFIG:fin>>:/O2>)
    else()
        add_compile_options($<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<CONFIG:dbg>>:-O0> $<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<CONFIG:opt>>:-O2> $<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<CONFIG:fin>>:-O3>)
    endif()
endfunction()

function(nwb_optimize_host_compiler target)
    if(NOT TARGET ${target})
        return()
    endif()
    if(NWB_COMPILER_FRONTEND_MSVC)
        target_compile_options(${target} PRIVATE $<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<CONFIG:dbg>>:/O2> $<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<CONFIG:dbg>>:/Ob2>)
    else()
        target_compile_options(${target} PRIVATE $<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<CONFIG:dbg>>:-O2>)
    endif()
endfunction()

function(nwb_apply_engine_runtime target)
    if(WIN32)
        set_property(TARGET ${target} PROPERTY
            MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:dbg>:Debug>DLL")
    endif()
    set_property(TARGET ${target} APPEND PROPERTY COMPILE_DEFINITIONS
        $<$<CONFIG:dbg>:_DEBUG>
        $<$<CONFIG:opt>:NDEBUG>
        $<$<CONFIG:fin>:NDEBUG>)
endfunction()

function(nwb_apply_codegen target)
    set_target_properties(${target} PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)

    nwb_apply_latest_cxx(${target})
    nwb_apply_debug_symbols(${target})

    nwb_apply_engine_runtime(${target})
    target_compile_definitions(${target} PRIVATE $<$<CONFIG:dbg>:NWB_DEBUG> $<$<CONFIG:opt>:NWB_OPTIMIZE> $<$<CONFIG:fin>:NWB_FINAL> $<$<CONFIG:dbg>:FOUNDATION_DEBUG> $<$<CONFIG:opt>:FOUNDATION_OPTIMIZE> $<$<CONFIG:fin>:FOUNDATION_FINAL>)

    if(WIN32)
        target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    endif()

    if(NWB_COMPILER_FRONTEND_MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /GR- /wd4201 $<$<CONFIG:dbg>:/Ob0> $<$<CONFIG:dbg>:/Oy-> $<$<CONFIG:opt>:/Ob1> $<$<CONFIG:opt>:/Oy-> $<$<CONFIG:fin>:/Ob2> $<$<CONFIG:fin>:/Oy>)
        target_link_options(${target} PRIVATE $<$<CONFIG:dbg>:/DEBUG> $<$<CONFIG:opt>:/DEBUG> $<$<CONFIG:opt>:/OPT:REF> $<$<CONFIG:opt>:/OPT:ICF> $<$<CONFIG:fin>:/DEBUG> $<$<CONFIG:fin>:/OPT:REF> $<$<CONFIG:fin>:/OPT:ICF>)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>
            -fasynchronous-unwind-tables $<$<CONFIG:dbg>:-g> $<$<CONFIG:dbg>:-fno-omit-frame-pointer> $<$<CONFIG:opt>:-g> $<$<CONFIG:opt>:-fno-omit-frame-pointer> $<$<CONFIG:fin>:-g> $<$<CONFIG:fin>:-fomit-frame-pointer>)
    endif()
endfunction()
