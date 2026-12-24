set(_nwb_dr_flac_sources
    "${CMAKE_CURRENT_LIST_DIR}/dr_flac.c"
)
add_library(nwb_vendor_dr_flac STATIC ${_nwb_dr_flac_sources})
add_library(nwb::dr_flac ALIAS nwb_vendor_dr_flac)
target_include_directories(nwb_vendor_dr_flac SYSTEM PUBLIC "${CMAKE_CURRENT_LIST_DIR}")
target_compile_definitions(nwb_vendor_dr_flac PUBLIC DR_FLAC_NO_STDIO DR_FLAC_NO_OGG)
if(NOT WIN32)
    target_link_libraries(nwb_vendor_dr_flac PRIVATE m)
endif()
nwb_disable_vendor_warnings(nwb_vendor_dr_flac)
nwb_apply_debug_symbols(nwb_vendor_dr_flac)
