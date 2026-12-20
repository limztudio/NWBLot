if(NWB_BUILD_UTILITIES)
    nwb_declare_adhd_binding(nwb_adhd_nlohmann_json NAMESPACE "NWB::Bindings::Json" SOURCES "${CMAKE_CURRENT_LIST_DIR}/json.adhd")
    target_link_libraries(nwb_adhd_nlohmann_json PUBLIC nwb::nlohmann_json)
endif()
