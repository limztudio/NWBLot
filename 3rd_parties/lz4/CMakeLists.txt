if(TARGET nwb::lz4)
    return()
endif()

add_library(nwb_vendor_lz4 STATIC
    "${CMAKE_CURRENT_LIST_DIR}/lib/lz4.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/lz4hc.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/lz4.h"
    "${CMAKE_CURRENT_LIST_DIR}/lib/lz4hc.h"
)
add_library(nwb::lz4 ALIAS nwb_vendor_lz4)

target_include_directories(nwb_vendor_lz4 SYSTEM PUBLIC
    "${CMAKE_CURRENT_LIST_DIR}/lib"
)

nwb_disable_vendor_warnings(nwb_vendor_lz4)
nwb_apply_debug_symbols(nwb_vendor_lz4)
nwb_skip_unity_build_sources(
    "${CMAKE_CURRENT_LIST_DIR}/lib/lz4hc.c"
)
