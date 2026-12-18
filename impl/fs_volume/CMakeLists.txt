nwb_declare_static_library(nwb_fs_volume)
nwb_target_adhd_sources(nwb_fs_volume
    NAMESPACE "NWB::Impl::FsVolume"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/factory.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/volume_file_system.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/volume_io.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/volume_metadata.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/volume_mount.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/volume_naming.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/volume_segment_compact.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/volume_segment_transfer.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/volume_staging.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/volume_types.adhd"
)
target_link_libraries(nwb_fs_volume PUBLIC nwb_filesystem)

if(NWB_BUILD_PIPELINE)
    nwb_declare_static_library(nwb_fs_volume_cook)
    nwb_target_adhd_sources(nwb_fs_volume_cook NAMESPACE "NWB::Impl::FsVolume" SOURCES "${CMAKE_CURRENT_LIST_DIR}/volume_publisher.adhd")
    target_compile_definitions(nwb_fs_volume_cook PRIVATE NWB_COOK=1)
    target_link_libraries(nwb_fs_volume_cook PUBLIC nwb_fs_volume nwb_assets_volume_cook)
endif()
