nwb_declare_static_library(nwb_os)
nwb_target_sources(nwb_os PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/window/surface.h"
    "${CMAKE_CURRENT_LIST_DIR}/window/window_dimensions.h"
    "${CMAKE_CURRENT_LIST_DIR}/window/window.h"
    "${CMAKE_CURRENT_LIST_DIR}/clipboard/*.h"
    "${CMAKE_CURRENT_LIST_DIR}/clipboard/*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/cursor/*.h"
    "${CMAKE_CURRENT_LIST_DIR}/cursor/*.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/accessibility/*.h"
    "${CMAKE_CURRENT_LIST_DIR}/accessibility/*.cpp"
)
target_link_libraries(nwb_os PUBLIC nwb_alloc nwb_input PRIVATE nwb_common)

if(WIN32)
    nwb_target_sources(nwb_os PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/window/win32/*.h"
        "${CMAKE_CURRENT_LIST_DIR}/window/win32/*.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/clipboard/win32/*.h"
        "${CMAKE_CURRENT_LIST_DIR}/clipboard/win32/*.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/cursor/win32/*.h"
        "${CMAKE_CURRENT_LIST_DIR}/cursor/win32/*.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/accessibility/win32/*.h"
        "${CMAKE_CURRENT_LIST_DIR}/accessibility/win32/*.cpp"
    )
    target_link_libraries(nwb_os PRIVATE user32 oleaut32)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    nwb_target_sources(nwb_os PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/linux/x11_lib.h"
        "${CMAKE_CURRENT_LIST_DIR}/window/linux/linux_window_backend.h"
        "${CMAKE_CURRENT_LIST_DIR}/window/linux/linux_window.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/window/linux/x11/*.h"
        "${CMAKE_CURRENT_LIST_DIR}/window/linux/x11/*.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/clipboard/linux/*.h"
        "${CMAKE_CURRENT_LIST_DIR}/clipboard/linux/*.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/clipboard/linux/x11/*.h"
        "${CMAKE_CURRENT_LIST_DIR}/clipboard/linux/x11/*.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/cursor/linux/x11/*.h"
        "${CMAKE_CURRENT_LIST_DIR}/cursor/linux/x11/*.cpp"
    )
    target_link_libraries(nwb_os PRIVATE nwb::x11)

    if(TARGET nwb::wayland)
        nwb_target_sources(nwb_os PRIVATE
            "${CMAKE_CURRENT_LIST_DIR}/window/linux/wayland/*.h"
            "${CMAKE_CURRENT_LIST_DIR}/window/linux/wayland/*.cpp"
            "${CMAKE_CURRENT_LIST_DIR}/clipboard/linux/wayland/*.h"
            "${CMAKE_CURRENT_LIST_DIR}/clipboard/linux/wayland/*.cpp"
            "${CMAKE_CURRENT_LIST_DIR}/cursor/linux/wayland/*.h"
            "${CMAKE_CURRENT_LIST_DIR}/cursor/linux/wayland/*.cpp"
        )
        target_link_libraries(nwb_os PRIVATE nwb::wayland)
        target_compile_definitions(nwb_os PRIVATE NWB_WITH_WAYLAND=1)
        nwb_enable_wayland_protocol(nwb_os)
        include("${CMAKE_CURRENT_LIST_DIR}/clipboard/linux/wayland/primary_selection.cmake")
        nwb_enable_primary_selection_protocol(nwb_os)
    endif()
endif()
