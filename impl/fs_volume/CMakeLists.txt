nwb_declare_static_library(nwb_fs_volume)
nwb_target_sources(nwb_fs_volume PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/factory.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/volume_file_system.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/volume_io.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/volume_metadata.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/volume_segment_compact.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/volume_segment_transfer.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/volume_staging.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/*.h"
)
nwb_target_adhd_sources(nwb_fs_volume NAMESPACE "NWB::Impl::FsVolume" SOURCES "${CMAKE_CURRENT_LIST_DIR}/*.adhd")
target_link_libraries(nwb_fs_volume PUBLIC nwb_filesystem)

if(NWB_BUILD_PIPELINE)
    nwb_declare_static_library(nwb_fs_volume_cook)
    nwb_target_sources(nwb_fs_volume_cook PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/volume_publisher.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/volume_publisher.h"
    )
    target_compile_definitions(nwb_fs_volume_cook PRIVATE NWB_COOK=1)
    target_link_libraries(nwb_fs_volume_cook PUBLIC nwb_fs_volume nwb_assets_volume_cook)
endif()
