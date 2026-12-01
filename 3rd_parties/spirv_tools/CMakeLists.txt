if(TARGET nwb::spirv_tools)
    return()
endif()

include("${CMAKE_CURRENT_LIST_DIR}/sources.cmake")

add_library(nwb_vendor_spirv_tools STATIC ${NWB_SPIRV_TOOLS_SOURCES})
add_library(nwb::spirv_tools ALIAS nwb_vendor_spirv_tools)

set_target_properties(nwb_vendor_spirv_tools PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS OFF
)

target_include_directories(nwb_vendor_spirv_tools SYSTEM
    PUBLIC
        "${CMAKE_CURRENT_LIST_DIR}/include"
    PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}"
        "${CMAKE_CURRENT_LIST_DIR}/generated"
)

target_link_libraries(nwb_vendor_spirv_tools
    PUBLIC
        nwb::spirv_headers
)

if(WIN32)
    target_compile_definitions(nwb_vendor_spirv_tools
        PRIVATE
            SPIRV_WINDOWS
            _CRT_SECURE_NO_WARNINGS
            _SCL_SECURE_NO_WARNINGS
            NOMINMAX
            WIN32_LEAN_AND_MEAN
    )
    if(NWB_COMPILER_FRONTEND_MSVC)
        target_compile_options(nwb_vendor_spirv_tools PRIVATE /bigobj /utf-8 $<$<COMPILE_LANGUAGE:CXX>:/EHsc>)
    else()
        target_compile_options(nwb_vendor_spirv_tools PRIVATE -Wa,-mbig-obj)
    endif()
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_library(_nwb_spirv_tools_librt rt)
    if(_nwb_spirv_tools_librt)
        target_link_libraries(nwb_vendor_spirv_tools PRIVATE "${_nwb_spirv_tools_librt}")
    endif()
endif()

nwb_disable_vendor_warnings(nwb_vendor_spirv_tools)
nwb_apply_debug_symbols(nwb_vendor_spirv_tools)
nwb_skip_unity_build_sources(
    "${CMAKE_CURRENT_LIST_DIR}/source/opt/basic_block.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/opt/ir_context.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/opt/local_single_block_elim_pass.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/opt/local_single_store_elim_pass.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/opt/mem_pass.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/opt/pass.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/opt/reduce_load_size.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/spirv_reducer_options.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/val/validate_ray_tracing_reorder.cpp"
)
