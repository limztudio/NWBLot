nwb_declare_static_library(nwb_filesystem)
nwb_target_native_directories(nwb_filesystem PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
target_link_libraries(nwb_filesystem PUBLIC nwb_common nwb_alloc)

