nwb_declare_static_library(nwb_shader_bytecode)
target_sources(nwb_shader_bytecode PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/spirv_entry_point.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/spirv_entry_point.h"
)
target_link_libraries(nwb_shader_bytecode PUBLIC nwb_common)

nwb_declare_static_library(nwb_shader_archive)
target_sources(nwb_shader_archive PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/shader_archive.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/shader_archive.h"
)
target_link_libraries(nwb_shader_archive PUBLIC nwb_common)

nwb_declare_static_library(nwb_graphics_backend)
nwb_target_sources(nwb_graphics_backend PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/gpu_crash.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_timing*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/gpu_overlap_metric_tracker.cpp"
)
nwb_target_native_directories(nwb_graphics_backend PRIVATE HEADERS_ONLY "${CMAKE_CURRENT_LIST_DIR}")
nwb_target_native_directories(nwb_graphics_backend PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/backend_selection"
    "${CMAKE_CURRENT_LIST_DIR}/rhi"
)
if(NWB_GRAPHICS_BACKEND STREQUAL "Vulkan")
    target_compile_definitions(nwb_graphics_backend PUBLIC NWB_GRAPHICS_BACKEND_VULKAN=1 NWB_GRAPHICS_BACKEND_METAL=0)
    nwb_target_native_directories(nwb_graphics_backend PRIVATE "${CMAKE_CURRENT_LIST_DIR}/vulkan")
endif()
target_link_libraries(nwb_graphics_backend PUBLIC nwb_common nwb_cpu_task nwb_shader_bytecode)
target_link_libraries(nwb_graphics_backend PUBLIC nwb_perf)
target_link_libraries(nwb_graphics_backend PUBLIC nwb_telemetry)
target_link_libraries(nwb_graphics_backend PRIVATE nwb_filesystem)
if(NWB_GRAPHICS_BACKEND STREQUAL "Vulkan")
    target_link_libraries(nwb_graphics_backend PUBLIC nwb::volk)
    target_link_libraries(nwb_graphics_backend PRIVATE nwb::vma_headers nwb::aftermath_headers)
endif()

if(NWB_GRAPHICS_BACKEND STREQUAL "Vulkan" AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(nwb_graphics_backend PRIVATE nwb::x11)

    if(TARGET nwb::wayland)
        target_link_libraries(nwb_graphics_backend PRIVATE nwb::wayland)
        target_compile_definitions(nwb_graphics_backend PRIVATE NWB_WITH_WAYLAND=1)
    endif()
endif()

add_subdirectory(runtime)

