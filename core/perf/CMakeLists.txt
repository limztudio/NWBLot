nwb_declare_static_library(nwb_perf)
nwb_target_native_directories(nwb_perf PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
target_link_libraries(nwb_perf PUBLIC nwb_alloc nwb_cpu_task)

