include_guard(GLOBAL)

if(NOT DEFINED NWB_ENGINE_ROOT)
    get_filename_component(NWB_ENGINE_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()

function(nwb_probe_clang_triplet_version compiler_path out_var)
    execute_process(
        COMMAND "${compiler_path}" --version
        RESULT_VARIABLE _nwb_ver_rc
        OUTPUT_VARIABLE _nwb_ver_out
        ERROR_VARIABLE _nwb_ver_err
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    if(NOT _nwb_ver_rc EQUAL 0)
        message(FATAL_ERROR "Failed to query compiler version from ${compiler_path}: ${_nwb_ver_err}")
    endif()
    if(_nwb_ver_out MATCHES "clang version ([0-9]+\\.[0-9]+\\.[0-9]+)")
        set(${out_var} "${CMAKE_MATCH_1}" PARENT_SCOPE)
    else()
        message(FATAL_ERROR "Unable to identify Clang version from ${compiler_path} --version output:\n${_nwb_ver_out}")
    endif()
endfunction()

function(nwb_configure_string_literals)
    if(NWB_COMPILER_FRONTEND_MSVC)
        add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:/GF>)
    endif()

    option(NWB_OBFUSCATE_STRING_LITERALS "Pool and encode compiler string literals, decoding once before static initialization." ON)
    if(NOT NWB_OBFUSCATE_STRING_LITERALS)
        message(STATUS "String literals: Clang pooling enabled; obfuscation disabled")
        return()
    endif()

    nwb_probe_clang_triplet_version("${CMAKE_C_COMPILER}" _nwb_c_clang_version)
    nwb_probe_clang_triplet_version("${CMAKE_CXX_COMPILER}" _nwb_cxx_clang_version)
    if(NOT _nwb_c_clang_version STREQUAL _nwb_cxx_clang_version)
        message(FATAL_ERROR "String obfuscation requires matching C (${_nwb_c_clang_version}) and C++ (${_nwb_cxx_clang_version}) Clang versions.")
    endif()

    file(REAL_PATH "${CMAKE_CXX_COMPILER}" _nwb_compiler_real)
    get_filename_component(_nwb_compiler_bin_dir "${_nwb_compiler_real}" DIRECTORY)
    get_filename_component(_nwb_compiler_prefix "${_nwb_compiler_bin_dir}" DIRECTORY)
    set(_nwb_llvm_hints
        "${_nwb_compiler_prefix}/lib/cmake/llvm"
        "${_nwb_compiler_prefix}/lib64/cmake/llvm"
    )
    if(CMAKE_HOST_WIN32)
        string(TOLOWER "${CMAKE_HOST_SYSTEM_PROCESSOR}" _nwb_llvm_host)
        if(_nwb_llvm_host MATCHES "^(arm64|aarch64)$")
            set(_nwb_llvm_host aarch64)
        elseif(_nwb_llvm_host MATCHES "^(amd64|x64)$")
            set(_nwb_llvm_host x86_64)
        endif()
        if(_nwb_vs_installation AND NOT MSVC_DIA_SDK_DIR)
            set(MSVC_DIA_SDK_DIR "${_nwb_vs_installation}/DIA SDK")
        endif()
        if(MSVC_DIA_SDK_DIR)
            if(_nwb_llvm_host STREQUAL "aarch64")
                set(_nwb_dia_arch arm64)
            else()
                set(_nwb_dia_arch amd64)
            endif()
            find_library(DIASDK_LIBRARIES NAMES diaguids PATHS "${MSVC_DIA_SDK_DIR}/lib/${_nwb_dia_arch}" NO_DEFAULT_PATH)
        endif()
        list(APPEND _nwb_llvm_hints
            "${NWB_ENGINE_ROOT}/__cmake/toolchains/clang+llvm-${_nwb_cxx_clang_version}-${_nwb_llvm_host}-pc-windows-msvc/lib/cmake/llvm"
        )
        if(NOT CMAKE_SOURCE_DIR STREQUAL NWB_ENGINE_ROOT)
            list(APPEND _nwb_llvm_hints
                "${CMAKE_SOURCE_DIR}/__cmake/toolchains/clang+llvm-${_nwb_cxx_clang_version}-${_nwb_llvm_host}-pc-windows-msvc/lib/cmake/llvm"
            )
        endif()
    endif()
    find_program(_nwb_llvm_config NAMES llvm-config llvm-config.exe HINTS "${_nwb_compiler_bin_dir}" NO_DEFAULT_PATH)
    if(_nwb_llvm_config)
        execute_process(
            COMMAND "${_nwb_llvm_config}" --cmakedir
            RESULT_VARIABLE _nwb_llvm_cmakedir_rc
            OUTPUT_VARIABLE _nwb_llvm_cmakedir
            OUTPUT_STRIP_TRAILING_WHITESPACE
        )
        if(_nwb_llvm_cmakedir_rc EQUAL 0 AND EXISTS "${_nwb_llvm_cmakedir}")
            list(PREPEND _nwb_llvm_hints "${_nwb_llvm_cmakedir}")
        endif()
    endif()

    find_package(LLVM CONFIG QUIET HINTS ${_nwb_llvm_hints})
    if(NOT LLVM_FOUND)
        message(FATAL_ERROR
            "String obfuscation requires LLVM development headers and CMake package matching ${CMAKE_CXX_COMPILER} (${_nwb_cxx_clang_version}). "
            "Install LLVM development files, set -DLLVM_DIR=<path/to/lib/cmake/llvm>, or disable with -DNWB_OBFUSCATE_STRING_LITERALS=OFF."
        )
    endif()

    set(_nwb_llvm_pkg_version "${LLVM_VERSION_MAJOR}.${LLVM_VERSION_MINOR}.${LLVM_VERSION_PATCH}")
    if(NOT _nwb_llvm_pkg_version STREQUAL _nwb_cxx_clang_version)
        message(FATAL_ERROR
            "Host LLVM package version (${_nwb_llvm_pkg_version}) differs from Clang compiler version (${_nwb_cxx_clang_version}). "
            "Set -DLLVM_DIR to the matching LLVM installation or disable with -DNWB_OBFUSCATE_STRING_LITERALS=OFF."
        )
    endif()

    if(WIN32 AND NOT CMAKE_MSVC_RUNTIME_LIBRARY)
        set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreadedDLL)
    endif()
    if(WIN32 AND ((LLVM_ENABLE_ZLIB AND NOT TARGET ZLIB::ZLIB) OR (LLVM_ENABLE_ZSTD AND NOT TARGET zstd::libzstd_static)))
        add_library(nwb_string_literal_compression STATIC)
        set_target_properties(nwb_string_literal_compression PROPERTIES UNITY_BUILD OFF MSVC_RUNTIME_LIBRARY "${CMAKE_MSVC_RUNTIME_LIBRARY}")
        if(LLVM_ENABLE_ZLIB AND NOT TARGET ZLIB::ZLIB)
            target_sources(nwb_string_literal_compression PRIVATE "$<FILTER:$<TARGET_PROPERTY:nwb_vendor_zlib,SOURCES>,INCLUDE,/zlib/[^/]+[.]c$>")
            target_compile_definitions(nwb_string_literal_compression PRIVATE "$<TARGET_PROPERTY:nwb_vendor_zlib,COMPILE_DEFINITIONS>")
            add_library(ZLIB::ZLIB ALIAS nwb_string_literal_compression)
        endif()
        if(LLVM_ENABLE_ZSTD AND NOT TARGET zstd::libzstd_static)
            target_sources(nwb_string_literal_compression PRIVATE
                "${NWB_ENGINE_ROOT}/3rd_parties/zstd/src/zstd.c"
                "${NWB_ENGINE_ROOT}/3rd_parties/xxhash/xxhash.c"
            )
            target_include_directories(nwb_string_literal_compression PRIVATE "${NWB_ENGINE_ROOT}/3rd_parties/xxhash")
            add_library(zstd::libzstd_static ALIAS nwb_string_literal_compression)
        endif()
    endif()

    add_library(nwb_string_literal_pass MODULE
        "${NWB_ENGINE_ROOT}/global/string_literal_pass.cpp"
        "${NWB_ENGINE_ROOT}/global/string_literal_format.h"
    )
    nwb_mark_tool_executable(nwb_string_literal_pass)
    set_target_properties(nwb_string_literal_pass PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED YES
        CXX_EXTENSIONS NO
        POSITION_INDEPENDENT_CODE ON
        UNITY_BUILD OFF
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/string_literal_pass"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/string_literal_pass"
    )
    foreach(_nwb_pass_cfg IN LISTS NWB_BUILD_CONFIGURATIONS)
        string(TOUPPER "${_nwb_pass_cfg}" _nwb_pass_cfg_upper)
        set_target_properties(nwb_string_literal_pass PROPERTIES
            "LIBRARY_OUTPUT_DIRECTORY_${_nwb_pass_cfg_upper}" "${CMAKE_BINARY_DIR}/string_literal_pass/${_nwb_pass_cfg}"
            "RUNTIME_OUTPUT_DIRECTORY_${_nwb_pass_cfg_upper}" "${CMAKE_BINARY_DIR}/string_literal_pass/${_nwb_pass_cfg}"
            "ARCHIVE_OUTPUT_DIRECTORY_${_nwb_pass_cfg_upper}" "${CMAKE_BINARY_DIR}/string_literal_pass/${_nwb_pass_cfg}"
        )
    endforeach()

    set(_nwb_llvm_filtered_includes "")
    foreach(_nwb_llvm_inc IN LISTS LLVM_INCLUDE_DIRS)
        if(NOT _nwb_llvm_inc IN_LIST CMAKE_CXX_IMPLICIT_INCLUDE_DIRECTORIES)
            list(APPEND _nwb_llvm_filtered_includes "${_nwb_llvm_inc}")
        endif()
    endforeach()
    if(_nwb_llvm_filtered_includes)
        target_include_directories(nwb_string_literal_pass SYSTEM PRIVATE ${_nwb_llvm_filtered_includes})
    endif()
    target_include_directories(nwb_string_literal_pass PRIVATE "${NWB_ENGINE_ROOT}")

    if(LLVM_DEFINITIONS)
        separate_arguments(_nwb_llvm_defs NATIVE_COMMAND "${LLVM_DEFINITIONS}")
        target_compile_options(nwb_string_literal_pass PRIVATE ${_nwb_llvm_defs})
    endif()

    if(NWB_COMPILER_FRONTEND_MSVC)
        target_compile_options(nwb_string_literal_pass PRIVATE
            $<$<CONFIG:tooldbg>:/Od>
            $<$<NOT:$<CONFIG:tooldbg>>:/O2>
            /EHs-c-
        )
        if(NOT LLVM_ENABLE_RTTI)
            target_compile_options(nwb_string_literal_pass PRIVATE /GR-)
        endif()
    else()
        target_compile_options(nwb_string_literal_pass PRIVATE
            -Wall
            -Wextra
            $<$<CONFIG:tooldbg>:-O0>
            $<$<NOT:$<CONFIG:tooldbg>>:-O2>
            -fno-exceptions
        )
        if(NOT LLVM_ENABLE_RTTI)
            target_compile_options(nwb_string_literal_pass PRIVATE -fno-rtti)
        endif()
    endif()

    if(WIN32)
        set_target_properties(nwb_string_literal_pass PROPERTIES
            MSVC_RUNTIME_LIBRARY "${CMAKE_MSVC_RUNTIME_LIBRARY}"
            WINDOWS_EXPORT_ALL_SYMBOLS ON
        )
        if(CMAKE_MSVC_RUNTIME_LIBRARY STREQUAL "MultiThreaded" AND EXISTS "${LLVM_INSTALL_PREFIX}/lib/msvc/libcpmt.lib")
            target_link_libraries(nwb_string_literal_pass PRIVATE
                "${LLVM_INSTALL_PREFIX}/lib/msvc/libcpmt.lib"
                "${LLVM_INSTALL_PREFIX}/lib/msvc/libcmt.lib"
                "${LLVM_INSTALL_PREFIX}/lib/msvc/libvcruntime.lib"
            )
        endif()
        if(TARGET LLVM)
            target_link_libraries(nwb_string_literal_pass PRIVATE LLVM)
        else()
            llvm_map_components_to_libnames(_nwb_llvm_libs core passes support targetparser)
            target_link_libraries(nwb_string_literal_pass PRIVATE ${_nwb_llvm_libs})
        endif()
    endif()

    nwb_get_string_literal_pass_plugin_path(_nwb_pass_plugin_file)
    if(CMAKE_GENERATOR STREQUAL "Ninja Multi-Config")
        set(_nwb_pass_ready_stamp "${CMAKE_BINARY_DIR}/string_literal_pass/.nwb_string_literal_pass_ready_$<CONFIG>.stamp")
        add_custom_command(OUTPUT "${_nwb_pass_ready_stamp}"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_BINARY_DIR}/string_literal_pass"
            COMMAND "${CMAKE_COMMAND}" -E touch "${_nwb_pass_ready_stamp}"
            DEPENDS "${_nwb_pass_plugin_file}"
            VERBATIM
        )
        add_custom_target(nwb_string_literal_pass_ready
            DEPENDS "${_nwb_pass_ready_stamp}"
        )
    else()
        add_custom_target(nwb_string_literal_pass_ready
            DEPENDS "${_nwb_pass_plugin_file}"
        )
        add_dependencies(nwb_string_literal_pass_ready nwb_string_literal_pass)
    endif()

    message(STATUS "String literals: pooled, encoded through native LLVM ${_nwb_llvm_pkg_version} pass plugin, decoded once before static initialization")
endfunction()

function(nwb_get_string_literal_pass_plugin_path out_var)
    if(CMAKE_GENERATOR STREQUAL "Ninja Multi-Config")
        set(${out_var} "${CMAKE_BINARY_DIR}/string_literal_pass/$<IF:$<CONFIG:tooldbg>,tooldbg,fin>/$<TARGET_FILE_NAME:nwb_string_literal_pass>" PARENT_SCOPE)
    else()
        set(${out_var} "$<TARGET_FILE:nwb_string_literal_pass>" PARENT_SCOPE)
    endif()
endfunction()

function(nwb_attach_string_literal_targets directory)
    get_property(_nwb_literal_targets DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
    foreach(_nwb_literal_target IN LISTS _nwb_literal_targets)
        if(_nwb_literal_target STREQUAL "nwb_string_literal_pass"
            OR _nwb_literal_target STREQUAL "nwb_string_literal_pass_ready"
            OR _nwb_literal_target STREQUAL "nwb_string_literal_compression"
            OR _nwb_literal_target STREQUAL "nwb_string_literal_runtime")
            continue()
        endif()
        get_target_property(_nwb_literal_imported "${_nwb_literal_target}" IMPORTED)
        if(_nwb_literal_imported)
            continue()
        endif()
        get_target_property(_nwb_literal_alias "${_nwb_literal_target}" ALIASED_TARGET)
        if(_nwb_literal_alias)
            continue()
        endif()

        get_target_property(_nwb_literal_target_type "${_nwb_literal_target}" TYPE)
        if(_nwb_literal_target_type MATCHES "^(EXECUTABLE|SHARED_LIBRARY|MODULE_LIBRARY|STATIC_LIBRARY|OBJECT_LIBRARY)$")
            nwb_get_string_literal_pass_plugin_path(_nwb_pass_plugin_file)
            if(NWB_COMPILER_FRONTEND_MSVC)
                target_compile_options("${_nwb_literal_target}" PRIVATE
                    "$<$<COMPILE_LANGUAGE:C,CXX>:/clang:-fpass-plugin=${_nwb_pass_plugin_file}>"
                )
            else()
                target_compile_options("${_nwb_literal_target}" PRIVATE
                    "$<$<COMPILE_LANGUAGE:C,CXX>:-fpass-plugin=${_nwb_pass_plugin_file}>"
                )
            endif()
            add_dependencies("${_nwb_literal_target}" nwb_string_literal_pass_ready)
        endif()

        if(_nwb_literal_target_type MATCHES "^(EXECUTABLE|SHARED_LIBRARY|MODULE_LIBRARY)$")
            target_sources("${_nwb_literal_target}" PRIVATE
                $<TARGET_OBJECTS:nwb_string_literal_runtime>
            )
        endif()
    endforeach()

    get_property(_nwb_literal_subdirectories DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    foreach(_nwb_literal_subdirectory IN LISTS _nwb_literal_subdirectories)
        nwb_attach_string_literal_targets("${_nwb_literal_subdirectory}")
    endforeach()
endfunction()

function(nwb_finalize_string_literals)
    if(NWB_OBFUSCATE_STRING_LITERALS)
        nwb_attach_string_literal_targets("${CMAKE_SOURCE_DIR}")
    endif()
endfunction()
