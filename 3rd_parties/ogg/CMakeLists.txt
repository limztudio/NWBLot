set(_nwb_ogg_sources
    "${CMAKE_CURRENT_LIST_DIR}/src/bitwise.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/framing.c"
)
add_library(nwb_vendor_ogg STATIC ${_nwb_ogg_sources})
add_library(nwb::ogg ALIAS nwb_vendor_ogg)
nwb_skip_unity_build_sources(${_nwb_ogg_sources})
target_include_directories(nwb_vendor_ogg SYSTEM PUBLIC "${CMAKE_CURRENT_LIST_DIR}/include")
nwb_disable_vendor_warnings(nwb_vendor_ogg)
nwb_apply_debug_symbols(nwb_vendor_ogg)
