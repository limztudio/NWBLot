nwb_declare_static_library(nwb_input)
nwb_target_sources(nwb_input PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/*.c"
    "${CMAKE_CURRENT_LIST_DIR}/*.cc"
    "${CMAKE_CURRENT_LIST_DIR}/*.cxx"
    "${CMAKE_CURRENT_LIST_DIR}/*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/*.h"
    "${CMAKE_CURRENT_LIST_DIR}/*.hh"
    "${CMAKE_CURRENT_LIST_DIR}/*.hxx"
    "${CMAKE_CURRENT_LIST_DIR}/*.hpp"
    "${CMAKE_CURRENT_LIST_DIR}/*.inl"
    "${CMAKE_CURRENT_LIST_DIR}/*.ipp"
    "${CMAKE_CURRENT_LIST_DIR}/*.ixx"
    "${CMAKE_CURRENT_LIST_DIR}/text/*.c"
    "${CMAKE_CURRENT_LIST_DIR}/text/*.cc"
    "${CMAKE_CURRENT_LIST_DIR}/text/*.cxx"
    "${CMAKE_CURRENT_LIST_DIR}/text/*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/text/*.h"
    "${CMAKE_CURRENT_LIST_DIR}/text/*.hh"
    "${CMAKE_CURRENT_LIST_DIR}/text/*.hxx"
    "${CMAKE_CURRENT_LIST_DIR}/text/*.hpp"
    "${CMAKE_CURRENT_LIST_DIR}/text/*.inl"
    "${CMAKE_CURRENT_LIST_DIR}/text/*.ipp"
    "${CMAKE_CURRENT_LIST_DIR}/text/*.ixx"
    "${CMAKE_CURRENT_LIST_DIR}/text/linux/x11/text_input_dispatch.h"
    "${CMAKE_CURRENT_LIST_DIR}/text/linux/x11/text_input_key_history.h"
    "${CMAKE_CURRENT_LIST_DIR}/text/linux/x11/text_input_key_history.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/text/linux/x11/text_input_preedit.h"
    "${CMAKE_CURRENT_LIST_DIR}/text/linux/x11/text_input_preedit_buffer.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/text/linux/wayland/text_input_state.h"
    "${CMAKE_CURRENT_LIST_DIR}/text/linux/wayland/text_input_state.cpp"
)
target_link_libraries(nwb_input PUBLIC nwb_common nwb_alloc)

if(WIN32)
    nwb_target_sources(nwb_input PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/gamepad/gamepad_common.h"
        "${CMAKE_CURRENT_LIST_DIR}/gamepad/win32/*.h"
        "${CMAKE_CURRENT_LIST_DIR}/gamepad/win32/*.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/text/win32/*.h"
        "${CMAKE_CURRENT_LIST_DIR}/text/win32/*.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/platform/input_helpers.h"
        "${CMAKE_CURRENT_LIST_DIR}/platform/win32/*.h"
        "${CMAKE_CURRENT_LIST_DIR}/platform/win32/*.cpp"
    )
    target_link_libraries(nwb_input PRIVATE user32 imm32)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    nwb_target_sources(nwb_input PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/linux/x11_lib.h"
        "${CMAKE_CURRENT_LIST_DIR}/gamepad/gamepad_common.h"
        "${CMAKE_CURRENT_LIST_DIR}/gamepad/linux/*.h"
        "${CMAKE_CURRENT_LIST_DIR}/gamepad/linux/*.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/platform/input_helpers.h"
        "${CMAKE_CURRENT_LIST_DIR}/platform/linux/x11/*.h"
        "${CMAKE_CURRENT_LIST_DIR}/platform/linux/x11/*.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/text/linux/x11/text_input.h"
        "${CMAKE_CURRENT_LIST_DIR}/text/linux/x11/text_input_service.h"
        "${CMAKE_CURRENT_LIST_DIR}/text/linux/x11/text_input_service.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/text/linux/x11/text_input_preedit.cpp"
    )
    target_link_libraries(nwb_input PRIVATE nwb::x11)

    if(TARGET nwb::wayland)
        nwb_target_sources(nwb_input PRIVATE
            "${CMAKE_CURRENT_LIST_DIR}/platform/linux/wayland/*.h"
            "${CMAKE_CURRENT_LIST_DIR}/platform/linux/wayland/*.cpp"
            "${CMAKE_CURRENT_LIST_DIR}/text/linux/wayland/text_input.h"
            "${CMAKE_CURRENT_LIST_DIR}/text/linux/wayland/text_input_service.h"
            "${CMAKE_CURRENT_LIST_DIR}/text/linux/wayland/text_input_service.cpp"
            "${CMAKE_CURRENT_LIST_DIR}/text/linux/wayland/text_input_protocol.cpp"
        )
        target_link_libraries(nwb_input PRIVATE nwb::wayland)
        target_compile_definitions(nwb_input PRIVATE NWB_WITH_WAYLAND=1)
        include("${CMAKE_CURRENT_LIST_DIR}/text/linux/wayland/text_input.cmake")
        nwb_enable_text_input_protocol(nwb_input)
    endif()
endif()
