if(TARGET nwb::glslang)
    return()
endif()

find_package(Threads REQUIRED)
include("${CMAKE_CURRENT_LIST_DIR}/sources.cmake")

add_library(nwb_vendor_glslang STATIC ${NWB_GLSLANG_SOURCES})
add_library(nwb::glslang ALIAS nwb_vendor_glslang)

set_target_properties(nwb_vendor_glslang PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS OFF
)

target_compile_definitions(nwb_vendor_glslang
    PUBLIC
        ENABLE_OPT=1
        ENABLE_SPIRV
)
if(WIN32)
    target_compile_definitions(nwb_vendor_glslang
        PRIVATE
            GLSLANG_OSINCLUDE_WIN32
            _CRT_SECURE_NO_WARNINGS
            NOMINMAX
            WIN32_LEAN_AND_MEAN
    )
    if(NWB_COMPILER_FRONTEND_MSVC)
        target_compile_options(nwb_vendor_glslang PRIVATE /bigobj /utf-8 $<$<COMPILE_LANGUAGE:CXX>:/EHsc>)
    else()
        target_compile_options(nwb_vendor_glslang PRIVATE -Wa,-mbig-obj)
    endif()
else()
    target_compile_definitions(nwb_vendor_glslang PRIVATE GLSLANG_OSINCLUDE_UNIX)
endif()

target_include_directories(nwb_vendor_glslang SYSTEM
    PUBLIC
        "${CMAKE_CURRENT_LIST_DIR}"
        "${CMAKE_CURRENT_LIST_DIR}/generated"
)

target_link_libraries(nwb_vendor_glslang
    PUBLIC
        nwb::spirv_headers
        nwb::spirv_tools
    PRIVATE
        Threads::Threads
)

nwb_disable_vendor_warnings(nwb_vendor_glslang)
nwb_apply_debug_symbols(nwb_vendor_glslang)
nwb_skip_unity_build_sources(
    "${CMAKE_CURRENT_LIST_DIR}/SPIRV/SpvBuilder.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/glslang/MachineIndependent/glslang_tab.cpp"
)
