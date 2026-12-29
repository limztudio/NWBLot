nwb_declare_static_library(nwb_gpu_task)
nwb_target_native_directories(nwb_gpu_task PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}"
    "${CMAKE_CURRENT_LIST_DIR}/capture"
    "${CMAKE_CURRENT_LIST_DIR}/compiler"
    "${CMAKE_CURRENT_LIST_DIR}/contributors"
    "${CMAKE_CURRENT_LIST_DIR}/graph"
    "${CMAKE_CURRENT_LIST_DIR}/runtime"
    "${CMAKE_CURRENT_LIST_DIR}/timing"
)

target_link_libraries(nwb_gpu_task PUBLIC nwb_graphics_backend nwb_cpu_task nwb_telemetry)

