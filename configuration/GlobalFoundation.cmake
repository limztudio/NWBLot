if(NWB_OBFUSCATE_STRING_LITERALS)
    add_library(nwb_string_literal_runtime OBJECT
        "${PROJECT_SOURCE_DIR}/global/string_literal_runtime.cpp"
        "${PROJECT_SOURCE_DIR}/global/string_literal_format.h"
    )
    set_target_properties(nwb_string_literal_runtime PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_include_directories(nwb_string_literal_runtime PRIVATE "${PROJECT_SOURCE_DIR}")
    nwb_apply_codegen(nwb_string_literal_runtime)
    if(NWB_COMPILER_FRONTEND_MSVC)
        target_compile_options(nwb_string_literal_runtime PRIVATE /clang:-fno-autolink)
    else()
        target_compile_options(nwb_string_literal_runtime PRIVATE -fno-autolink)
    endif()
endif()

nwb_declare_static_library(global_foundation)
target_sources(global_foundation PRIVATE
    "${PROJECT_SOURCE_DIR}/global/arena_memory.cpp"
    "${PROJECT_SOURCE_DIR}/global/cpu_topology.cpp"
    "${PROJECT_SOURCE_DIR}/global/sha1.cpp"
    "${PROJECT_SOURCE_DIR}/global/sha256.cpp"
)
nwb_target_native_directories(global_foundation PRIVATE HEADERS_ONLY "${PROJECT_SOURCE_DIR}/global")
nwb_target_native_directories(global_foundation PRIVATE
    "${PROJECT_SOURCE_DIR}/global/container"
    "${PROJECT_SOURCE_DIR}/global/gpu"
    "${PROJECT_SOURCE_DIR}/global/gpu/cpu"
    "${PROJECT_SOURCE_DIR}/global/posix"
    "${PROJECT_SOURCE_DIR}/global/simd"
    "${PROJECT_SOURCE_DIR}/global/unicode"
)
