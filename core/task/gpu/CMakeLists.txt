nwb_declare_static_library(nwb_gpu_task)
nwb_target_native_directories(nwb_gpu_task PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}"
    "${CMAKE_CURRENT_LIST_DIR}/capture"
)

target_link_libraries(nwb_gpu_task PUBLIC nwb_graphics_backend nwb_cpu_task nwb_telemetry)

