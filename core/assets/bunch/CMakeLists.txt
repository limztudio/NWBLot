if(NWB_BUILD_PIPELINE)
    nwb_declare_static_library(nwb_assets_bunch_cook)
    nwb_target_native_directories(nwb_assets_bunch_cook PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
    target_link_libraries(nwb_assets_bunch_cook PUBLIC nwb_assets nwb_assets_cook nwb_metascript nwb_filesystem)
    target_compile_definitions(nwb_assets_bunch_cook PRIVATE NWB_COOK=1)
endif()

