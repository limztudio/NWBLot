if(TARGET nwb::slang)
    return()
endif()

find_package(Threads REQUIRED)
find_package(Python3 3.8 COMPONENTS Interpreter REQUIRED)

nwb_declare_vendor_headers(nwb_vendor_slang_headers nwb::slang_headers "${CMAKE_CURRENT_LIST_DIR}/include")
target_compile_definitions(nwb_vendor_slang_headers INTERFACE SLANG_STATIC)

set(_nwb_slang_gen_dir "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(_nwb_slang_core_module_header "${_nwb_slang_gen_dir}/slang-core-module-generated.h")
set(_nwb_slang_glsl_module_header "${_nwb_slang_gen_dir}/slang-glsl-module-generated.h")

add_custom_command(
    OUTPUT "${_nwb_slang_core_module_header}"
    COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_LIST_DIR}/cmake/bin_to_inc.py"
        "${CMAKE_CURRENT_LIST_DIR}/generated/slang-core-module.bin"
        "${_nwb_slang_core_module_header}"
    DEPENDS
        "${CMAKE_CURRENT_LIST_DIR}/cmake/bin_to_inc.py"
        "${CMAKE_CURRENT_LIST_DIR}/generated/slang-core-module.bin"
    COMMENT "Generating Slang embedded core module header"
    VERBATIM
)

add_custom_command(
    OUTPUT "${_nwb_slang_glsl_module_header}"
    COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_LIST_DIR}/cmake/bin_to_inc.py"
        "${CMAKE_CURRENT_LIST_DIR}/generated/slang-glsl-module.bin"
        "${_nwb_slang_glsl_module_header}"
    DEPENDS
        "${CMAKE_CURRENT_LIST_DIR}/cmake/bin_to_inc.py"
        "${CMAKE_CURRENT_LIST_DIR}/generated/slang-glsl-module.bin"
    COMMENT "Generating Slang embedded GLSL module header"
    VERBATIM
)

add_custom_target(nwb_vendor_slang_generated_modules
    DEPENDS
        "${_nwb_slang_core_module_header}"
        "${_nwb_slang_glsl_module_header}"
)

include("${CMAKE_CURRENT_LIST_DIR}/sources.cmake")

add_library(nwb_vendor_slang STATIC ${NWB_SLANG_SOURCES})
add_library(nwb::slang ALIAS nwb_vendor_slang)
add_dependencies(nwb_vendor_slang nwb_vendor_slang_generated_modules)

set_target_properties(nwb_vendor_slang PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON
)

target_include_directories(nwb_vendor_slang SYSTEM
    PRIVATE
        "${_nwb_slang_gen_dir}"
        "${CMAKE_CURRENT_LIST_DIR}/generated"
        "${CMAKE_CURRENT_LIST_DIR}/generated/fiddle"
        "${CMAKE_CURRENT_LIST_DIR}/generated/capability"
        "${CMAKE_CURRENT_LIST_DIR}/generated/slang-lookup-tables"
        "${CMAKE_CURRENT_LIST_DIR}/generated/core-module-meta"
        "${CMAKE_CURRENT_LIST_DIR}/generated/prelude"
        "${CMAKE_CURRENT_LIST_DIR}/include"
        "${CMAKE_CURRENT_LIST_DIR}/source"
        "${CMAKE_CURRENT_LIST_DIR}/source/core"
        "${CMAKE_CURRENT_LIST_DIR}/source/compiler-core"
        "${CMAKE_CURRENT_LIST_DIR}/source/slang"
        "${CMAKE_CURRENT_LIST_DIR}/prelude"
)

target_compile_definitions(nwb_vendor_slang
    PUBLIC
        SLANG_STATIC
    PRIVATE
        SLANG_ENABLE_DXIL_SUPPORT=0
        SLANG_ENABLE_WEBGPU=0
        SLANG_ENABLE_VALIDATION_VM_BYTECODE=0
        SLANG_EMBED_CORE_MODULE=1
        SLANG_EMBED_CORE_MODULE_SOURCE=1
        NWB_SLANG_STATIC_GLSLANG=1
        NWB_SLANG_STATIC_GLSL_MODULE=1
        SLANG_IGNORE_ABORT_MSG=1
        STB_IMAGE_STATIC
)

if(WIN32)
    target_compile_definitions(nwb_vendor_slang
        PRIVATE
            WIN32_LEAN_AND_MEAN
            VC_EXTRALEAN
            NOMINMAX
            UNICODE
            _UNICODE
            _CRT_SECURE_NO_WARNINGS
            _SCL_SECURE_NO_WARNINGS
    )
    if(NWB_COMPILER_FRONTEND_MSVC)
        target_compile_options(nwb_vendor_slang PRIVATE /bigobj /utf-8 $<$<COMPILE_LANGUAGE:CXX>:/EHsc>)
    else()
        target_compile_options(nwb_vendor_slang PRIVATE -Wa,-mbig-obj)
    endif()
endif()

target_link_libraries(nwb_vendor_slang
    PUBLIC
        nwb::slang_headers
    PRIVATE
        nwb::unordered_dense
        nwb::miniz
        nwb::lz4
        nwb::cmark
        nwb::spirv_headers
        nwb::spirv_tools
        nwb::glslang
        Threads::Threads
)

if(WIN32)
    target_link_libraries(nwb_vendor_slang PRIVATE advapi32 shell32 ole32)
else()
    target_link_libraries(nwb_vendor_slang PRIVATE ${CMAKE_DL_LIBS})
endif()

nwb_disable_vendor_warnings(nwb_vendor_slang)
nwb_apply_debug_symbols(nwb_vendor_slang)

add_executable(nwb_vendor_slangc
    "${CMAKE_CURRENT_LIST_DIR}/source/slangc/main.cpp"
)
add_executable(nwb::slangc ALIAS nwb_vendor_slangc)
nwb_mark_tool_executable(nwb_vendor_slangc)

set_target_properties(nwb_vendor_slangc PROPERTIES
    OUTPUT_NAME slangc
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS OFF
)

target_include_directories(nwb_vendor_slangc SYSTEM
    PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/include"
        "${CMAKE_CURRENT_LIST_DIR}/source"
        "${CMAKE_CURRENT_LIST_DIR}/generated"
)

target_compile_definitions(nwb_vendor_slangc
    PRIVATE
        SLANG_IGNORE_ABORT_MSG=1
)

if(WIN32)
    target_compile_definitions(nwb_vendor_slangc
        PRIVATE
            WIN32_LEAN_AND_MEAN
            VC_EXTRALEAN
            NOMINMAX
            UNICODE
            _UNICODE
            _CRT_SECURE_NO_WARNINGS
    )
    if(NWB_COMPILER_FRONTEND_MSVC)
        target_compile_options(nwb_vendor_slangc PRIVATE /utf-8 $<$<COMPILE_LANGUAGE:CXX>:/EHsc>)
    elseif(MINGW)
        target_link_options(nwb_vendor_slangc PRIVATE -municode)
    endif()
endif()

target_link_libraries(nwb_vendor_slangc PRIVATE nwb::slang nwb::unordered_dense)

nwb_disable_vendor_warnings(nwb_vendor_slangc)
nwb_apply_debug_symbols(nwb_vendor_slangc)
nwb_skip_unity_build_sources(
    "${CMAKE_CURRENT_LIST_DIR}/source/slang/slang-ir-autodiff.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/slang/slang-serialize-ir.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/slang-core-module/slang-embedded-core-module.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/slang-core-module/slang-embedded-core-module-source.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/source/slang-glsl-module/slang-embedded-glsl-module.cpp"
)
