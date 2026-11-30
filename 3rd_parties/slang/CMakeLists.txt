if(TARGET nwb::slang_headers)
    return()
endif()

nwb_declare_vendor_headers(nwb_vendor_slang_headers nwb::slang_headers "${CMAKE_CURRENT_LIST_DIR}/include")

set(_nwb_slang_compiler_lib "")
if(NWB_SLANGC_EXECUTABLE)
    get_filename_component(_nwb_slangc_dir "${NWB_SLANGC_EXECUTABLE}" DIRECTORY)
else()
    set(_nwb_slangc_dir "")
endif()

if(WIN32)
    find_file(_nwb_slang_compiler_lib
        NAMES slang-compiler.dll
        PATHS
            "${CMAKE_CURRENT_LIST_DIR}/lib/windows/${NWB_OUTPUT_ARCH}"
            "${_nwb_slangc_dir}"
            "${CMAKE_SOURCE_DIR}/__cmake/slang"
            "$ENV{VULKAN_SDK}/Bin"
        NO_DEFAULT_PATH
        NO_CMAKE_FIND_ROOT_PATH
        NO_CACHE
    )
else()
    find_file(_nwb_slang_compiler_lib
        NAMES libslang-compiler.so.0.2026.10.2 libslang-compiler.so
        PATHS
            "${CMAKE_CURRENT_LIST_DIR}/lib/linux/${NWB_OUTPUT_ARCH}"
            "${_nwb_slangc_dir}"
            "${CMAKE_SOURCE_DIR}/__cmake/slang"
            "$ENV{VULKAN_SDK}/lib"
        NO_DEFAULT_PATH
        NO_CMAKE_FIND_ROOT_PATH
        NO_CACHE
    )
endif()

if(_nwb_slang_compiler_lib AND EXISTS "${_nwb_slang_compiler_lib}")
    file(TO_CMAKE_PATH "${_nwb_slang_compiler_lib}" _nwb_slang_compiler_lib_norm)
    set_property(GLOBAL PROPERTY NWB_SLANG_COMPILER_LIB_PATH "${_nwb_slang_compiler_lib_norm}")
endif()

function(nwb_apply_slang_runtime target)
    get_property(_slang_lib GLOBAL PROPERTY NWB_SLANG_COMPILER_LIB_PATH)
    if(_slang_lib)
        target_compile_definitions(${target} PRIVATE "NWB_SLANG_COMPILER_LIB_PATH=\"${_slang_lib}\"")
    else()
        target_compile_definitions(${target} PRIVATE "NWB_SLANG_COMPILER_LIB_PATH=\"\"")
    endif()
endfunction()
