nwb_declare_static_library(nwb_assets_mesh_types)
nwb_target_adhd_sources(nwb_assets_mesh_types
    NAMESPACE "NWB::Impl"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/asset.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/meshlet/ref_encoding.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/meshlet/triangle_indices.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/meshlet/vertex_attributes.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/skin_asset.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/meshlet/bounds.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/meshlet/builder.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/meshlet/metrics.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/meshlet/ref_layout.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/meshlet/ref_builder.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/meshlet/score_state.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/meshlet/scoring.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/meshlet/construction.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/solid_topology.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/meshlet/stream_reorder.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/mesh_binary_codec.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/meshlet/cone_packing.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/meshlet/constants.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/meshlet/descriptor.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/meshlet/ref_decoding.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/payload_types.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/payload_validation.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/skin_binary_codec.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/skin_types.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/stream_validation.adhd"
)
target_link_libraries(nwb_assets_mesh_types PUBLIC nwb_assets nwb_assets_skeleton_types nwb_core_mesh)

nwb_declare_static_library(nwb_assets_mesh_metadata)
nwb_target_adhd_sources(nwb_assets_mesh_metadata
    NAMESPACE "NWB::Impl"
    SOURCES "${CMAKE_CURRENT_LIST_DIR}/metadata/*.adhd"
)
target_link_libraries(nwb_assets_mesh_metadata PUBLIC nwb_assets_mesh_types nwb_metascript)

nwb_declare_static_library(nwb_assets_mesh)
nwb_target_adhd_sources(nwb_assets_mesh
    NAMESPACE "NWB::Impl"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/meshlet/ref_validation.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/runtime.adhd"
)
target_link_libraries(nwb_assets_mesh PUBLIC nwb_assets nwb_assets_skeleton nwb_core_mesh nwb_assets_skeleton_types nwb_assets_mesh_types)

if(NWB_BUILD_PIPELINE)
    nwb_declare_static_library(nwb_assets_mesh_cook)
    nwb_target_adhd_sources(nwb_assets_mesh_cook
        NAMESPACE "NWB::Impl"
        SOURCES
            "${CMAKE_CURRENT_LIST_DIR}/runtime.adhd"
            "${CMAKE_CURRENT_LIST_DIR}/cook/mesh.adhd"
            "${CMAKE_CURRENT_LIST_DIR}/cook/meshlet_candidates.adhd"
            "${CMAKE_CURRENT_LIST_DIR}/cook/meshlet_growth.adhd"
            "${CMAKE_CURRENT_LIST_DIR}/cook/meshlet_triangles.adhd"
            "${CMAKE_CURRENT_LIST_DIR}/cook/skin.adhd"
    )
    target_link_libraries(nwb_assets_mesh_cook PUBLIC nwb_assets_mesh_metadata nwb_assets nwb_assets_skeleton_cook nwb_core_mesh nwb_metascript nwb_assets_skeleton_types nwb_assets_mesh_types nwb_cpu_task)
    target_compile_definitions(nwb_assets_mesh_cook PRIVATE NWB_COOK=1)

    nwb_declare_static_library(nwb_assets_mesh_volume_entries)
    nwb_target_adhd_sources(nwb_assets_mesh_volume_entries
        NAMESPACE "NWB::Impl"
        SOURCES
            "${CMAKE_CURRENT_LIST_DIR}/cook/volume_entries.adhd"
    )
    target_link_libraries(nwb_assets_mesh_volume_entries PRIVATE nwb_assets_mesh_cook nwb_assets_cook)
    target_compile_definitions(nwb_assets_mesh_volume_entries PRIVATE NWB_COOK=1)
endif()
