if(TARGET nwb::unordered_dense)
    return()
endif()

nwb_declare_vendor_headers(nwb_vendor_unordered_dense nwb::unordered_dense "${CMAKE_CURRENT_LIST_DIR}/include")
