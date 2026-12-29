nwb_declare_static_library(nwb_ecs)
nwb_target_native_directories(nwb_ecs PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
target_link_libraries(nwb_ecs PUBLIC nwb_common nwb_alloc nwb_cpu_task)

