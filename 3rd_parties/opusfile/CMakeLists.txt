set(_nwb_opusfile_sources
    "${CMAKE_CURRENT_LIST_DIR}/src/info.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/internal.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/opusfile.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/stream.c"
)
add_library(nwb_vendor_opusfile STATIC ${_nwb_opusfile_sources})
add_library(nwb::opusfile ALIAS nwb_vendor_opusfile)
nwb_skip_unity_build_sources(${_nwb_opusfile_sources})
target_include_directories(nwb_vendor_opusfile SYSTEM PUBLIC "${CMAKE_CURRENT_LIST_DIR}/include")
target_link_libraries(nwb_vendor_opusfile PUBLIC nwb::ogg nwb::opus)
if(NOT WIN32)
    target_link_libraries(nwb_vendor_opusfile PRIVATE m)
endif()
nwb_disable_vendor_warnings(nwb_vendor_opusfile)
nwb_apply_debug_symbols(nwb_vendor_opusfile)
