nwb_declare_static_library(nwb_audio)
nwb_target_sources(nwb_audio PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/renderer.h"
    "${CMAKE_CURRENT_LIST_DIR}/renderer.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/stream.h"
    "${CMAKE_CURRENT_LIST_DIR}/stream.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/runtime.h"
    "${CMAKE_CURRENT_LIST_DIR}/runtime.cpp"
)
target_link_libraries(nwb_audio PUBLIC nwb_alloc PRIVATE nwb::miniaudio)
