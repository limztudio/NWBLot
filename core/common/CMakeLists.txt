nwb_declare_static_library(nwb_common)
nwb_target_sources(nwb_common PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/*.c"
    "${CMAKE_CURRENT_LIST_DIR}/*.cc"
    "${CMAKE_CURRENT_LIST_DIR}/*.cxx"
    "${CMAKE_CURRENT_LIST_DIR}/*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/*.h"
    "${CMAKE_CURRENT_LIST_DIR}/*.hh"
    "${CMAKE_CURRENT_LIST_DIR}/*.hxx"
    "${CMAKE_CURRENT_LIST_DIR}/*.hpp"
    "${CMAKE_CURRENT_LIST_DIR}/*.inl"
    "${CMAKE_CURRENT_LIST_DIR}/*.ipp"
    "${CMAKE_CURRENT_LIST_DIR}/*.ixx"
)
target_link_libraries(nwb_common PUBLIC nwb_alloc nwb::tbb)

nwb_declare_static_library(nwb_xml)
nwb_target_adhd_sources(nwb_xml NAMESPACE "NWB::Core" NO_SHADERS SOURCES "${CMAKE_CURRENT_LIST_DIR}/xml.adhd")
target_link_libraries(nwb_xml PUBLIC nwb_common)
