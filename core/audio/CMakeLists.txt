nwb_declare_static_library(nwb_audio)
nwb_target_sources(nwb_audio PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/types.h"
    "${CMAKE_CURRENT_LIST_DIR}/clip.h"
    "${CMAKE_CURRENT_LIST_DIR}/clip.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/wave.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/voice.h"
    "${CMAKE_CURRENT_LIST_DIR}/voice.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/dsp.h"
    "${CMAKE_CURRENT_LIST_DIR}/dsp.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/dsp_samples.h"
    "${CMAKE_CURRENT_LIST_DIR}/dsp_render.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/dsp_effects.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/mixer.h"
    "${CMAKE_CURRENT_LIST_DIR}/mixer.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/mixer_render.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/renderer.h"
    "${CMAKE_CURRENT_LIST_DIR}/renderer.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/stream.h"
    "${CMAKE_CURRENT_LIST_DIR}/stream.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/runtime.h"
    "${CMAKE_CURRENT_LIST_DIR}/runtime.cpp"
)
target_link_libraries(nwb_audio PUBLIC nwb_alloc PRIVATE nwb::miniaudio)
