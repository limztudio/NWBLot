nwb_declare_static_library(nwb_alloc)
target_sources(nwb_alloc PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/core.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/persistent.cpp"
)
nwb_target_native_directories(nwb_alloc PRIVATE HEADERS_ONLY "${CMAKE_CURRENT_LIST_DIR}")
target_link_libraries(nwb_alloc PUBLIC global_foundation nwb::tbbmalloc)
target_compile_definitions(nwb_alloc PRIVATE __TBB_NO_IMPLICIT_LINKAGE=1 __TBBMALLOC_NO_IMPLICIT_LINKAGE=1)

