nwb_declare_static_library(nwb_graphics)
nwb_target_native_directories(nwb_graphics PRIVATE "${CMAKE_CURRENT_LIST_DIR}")

target_link_libraries(nwb_graphics PUBLIC nwb_graphics_backend nwb_gpu_task)

