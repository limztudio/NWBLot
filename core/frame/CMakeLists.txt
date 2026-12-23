nwb_declare_static_library(nwb_frame)
nwb_target_sources(nwb_frame PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/arena_names.h"
    "${CMAKE_CURRENT_LIST_DIR}/module.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/module.h"
    "${CMAKE_CURRENT_LIST_DIR}/runtime_context.h"
)
target_link_libraries(nwb_frame PUBLIC nwb_common nwb_alloc nwb_audio nwb_cpu_task nwb_graphics nwb_input nwb_os nwb_perf nwb_telemetry)
