nwb_declare_static_library(nwb_logstandalone)
nwb_target_adhd_sources(nwb_logstandalone NAMESPACE "NWB::Log" BOOTSTRAP NO_SHADERS SOURCES "${CMAKE_CURRENT_LIST_DIR}/standalone.adhd")
target_link_libraries(nwb_logstandalone PUBLIC nwb_logcommon)

nwb_declare_static_library(nwb_logclient)
nwb_target_adhd_sources(nwb_logclient NAMESPACE "NWB::Log" NO_SHADERS SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/http_log_transport.adhd"
    "${CMAKE_CURRENT_LIST_DIR}/module.adhd"
)
target_link_libraries(nwb_logclient PUBLIC nwb_logcommon nwb_adhd_curl)

