nwb_declare_static_library(nwb_common)
nwb_target_native_directories(nwb_common PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
target_link_libraries(nwb_common PUBLIC nwb_alloc nwb::tbb)

nwb_declare_static_library(nwb_xml)
nwb_target_adhd_sources(nwb_xml NAMESPACE "NWB::Core" NO_SHADERS SOURCES "${CMAKE_CURRENT_LIST_DIR}/xml.adhd")
target_link_libraries(nwb_xml PUBLIC nwb_common)
