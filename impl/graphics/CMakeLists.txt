nwb_declare_static_library(nwb_impl_graphics_common)
nwb_target_adhd_sources(nwb_impl_graphics_common
    NAMESPACE "NWB::Impl::GraphicsCommon"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/common/hdr10.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/common/math.adhd"
        "${CMAKE_CURRENT_LIST_DIR}/common/shader_math.adhd"
)
nwb_target_adhd_sources(nwb_impl_graphics_common
    NAMESPACE "NWB::Impl::GraphicsBindless"
    SOURCES
        "${CMAKE_CURRENT_LIST_DIR}/bindless/binding_slots.adhd"
)

nwb_declare_static_library(nwb_gpu_dispatch)
nwb_target_adhd_sources(nwb_gpu_dispatch
    NAMESPACE "NWB::Impl::GpuDispatch"
    SOURCES "${CMAKE_CURRENT_LIST_DIR}/dispatch/*.adhd"
)
target_link_libraries(nwb_gpu_dispatch PUBLIC nwb_impl_graphics_common nwb_assets_shader_loader nwb_graphics nwb_gpu_task)
