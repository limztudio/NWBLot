nwb_declare_static_library(nwb_logcommon)
nwb_target_adhd_sources(nwb_logcommon NAMESPACE "NWB::Log" BOOTSTRAP NO_SHADERS SOURCES "${CMAKE_CURRENT_LIST_DIR}/*.adhd")
target_link_libraries(nwb_logcommon PUBLIC nwb_common)

