if(TARGET nwb::spirv_headers)
    return()
endif()

nwb_declare_vendor_headers(nwb_vendor_spirv_headers nwb::spirv_headers "${CMAKE_CURRENT_LIST_DIR}/include")
