nwb_declare_static_library(nwb_logrgd)
nwb_target_adhd_sources(nwb_logrgd NAMESPACE "NWB::Log" NO_SHADERS SOURCES "${CMAKE_CURRENT_LIST_DIR}/*.adhd")
target_link_libraries(nwb_logrgd PUBLIC nwb_sdk_rgd nwb_common)

