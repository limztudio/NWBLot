set(_nwb_vorbis_sources
    "${CMAKE_CURRENT_LIST_DIR}/lib/mdct.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/smallft.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/block.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/envelope.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/window.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/lsp.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/lpc.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/synthesis.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/psy.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/info.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/floor1.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/floor0.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/res0.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/mapping0.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/registry.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/codebook.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/sharedbook.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/bitrate.c"
    "${CMAKE_CURRENT_LIST_DIR}/lib/vorbisfile.c"
)
add_library(nwb_vendor_vorbis STATIC ${_nwb_vorbis_sources})
add_library(nwb::vorbis ALIAS nwb_vendor_vorbis)
nwb_skip_unity_build_sources(${_nwb_vorbis_sources})
target_include_directories(nwb_vendor_vorbis SYSTEM PUBLIC "${CMAKE_CURRENT_LIST_DIR}/include")
target_include_directories(nwb_vendor_vorbis PRIVATE lib)
target_link_libraries(nwb_vendor_vorbis PUBLIC nwb::ogg)
if(NOT WIN32)
    target_compile_definitions(nwb_vendor_vorbis PRIVATE HAVE_ALLOCA_H=1)
    target_link_libraries(nwb_vendor_vorbis PRIVATE m)
endif()
nwb_disable_vendor_warnings(nwb_vendor_vorbis)
nwb_apply_debug_symbols(nwb_vendor_vorbis)
