if(NWB_BUILD_PIPELINE)
    nwb_declare_static_library(nwb_assets_adhd)
    nwb_target_adhd_sources(nwb_assets_adhd
        NAMESPACE "NWB::Impl"
        NO_SHADERS
        SOURCES
            "${CMAKE_CURRENT_LIST_DIR}/class_metadata.adhd"
            "${CMAKE_CURRENT_LIST_DIR}/interface_dispatch.adhd"
            "${CMAKE_CURRENT_LIST_DIR}/source.adhd"
    )
    target_link_libraries(nwb_assets_adhd PUBLIC nwb_assets_cook nwb_metascript_adhd)
    target_compile_definitions(nwb_assets_adhd PRIVATE NWB_COOK=1)
endif()
