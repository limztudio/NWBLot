nwb_declare_static_library(nwb_telemetry)
nwb_target_native_directories(nwb_telemetry PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}"
    "${CMAKE_CURRENT_LIST_DIR}/frame_graph"
)
target_link_libraries(nwb_telemetry PUBLIC nwb_common nwb_alloc nwb_perf)

