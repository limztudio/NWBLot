add_library(nwb_vendor_miniaudio STATIC miniaudio.c miniaudio.h)
add_library(nwb::miniaudio ALIAS nwb_vendor_miniaudio)

target_include_directories(nwb_vendor_miniaudio SYSTEM PUBLIC "${CMAKE_CURRENT_LIST_DIR}")
target_compile_definitions(nwb_vendor_miniaudio PUBLIC
    MA_NO_ENGINE
    MA_NO_NODE_GRAPH
    MA_NO_RESOURCE_MANAGER
    MA_NO_GENERATION
    MA_NO_DECODING
    MA_NO_ENCODING
    MA_NO_NULL
)
if(UNIX)
    find_package(Threads REQUIRED)
    target_link_libraries(nwb_vendor_miniaudio PRIVATE Threads::Threads ${CMAKE_DL_LIBS} m)
endif()
nwb_disable_vendor_warnings(nwb_vendor_miniaudio)
nwb_apply_debug_symbols(nwb_vendor_miniaudio)
