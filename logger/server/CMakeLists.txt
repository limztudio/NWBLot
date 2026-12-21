nwb_declare_static_library(nwb_logserver_core)
nwb_target_adhd_sources(nwb_logserver_core NAMESPACE "NWB::Log" NO_SHADERS SOURCES "${CMAKE_CURRENT_LIST_DIR}/*.adhd")
if(WIN32)
    nwb_target_adhd_sources(nwb_logserver_core NAMESPACE "NWB::Log" NO_SHADERS SOURCES "${CMAKE_CURRENT_LIST_DIR}/windows/*.adhd")
    nwb_target_adhd_definitions(nwb_logserver_core NWB_LOGSERVER_WINDOWS=1)
    target_sources(nwb_logserver_core PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/windows/list_window.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/windows/list_window.h"
    )
    target_link_libraries(nwb_logserver_core PUBLIC nwb_win32_symbols)
    target_link_libraries(nwb_logserver_core PRIVATE user32 gdi32)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    nwb_target_adhd_definitions(nwb_logserver_core NWB_LOGSERVER_LINUX=1)
endif()
if(TARGET nwb_adhd_aftermath)
    target_link_libraries(nwb_logserver_core PUBLIC nwb_adhd_aftermath)
    nwb_target_adhd_definitions(nwb_logserver_core NWB_LOGSERVER_AFTERMATH=1)
endif()
target_link_libraries(nwb_logserver_core
    PUBLIC
        nwb_adhd_microhttpd
        nwb_tool_cli
        nwb_common
        nwb_alloc
        nwb_crash
        nwb_logtelemetry
        nwb_logrgd
)

nwb_declare_executable(nwb_logserver)
nwb_target_application_entry(nwb_logserver "logger/server/main.adhd.h" "NWB::Log::RunLogServer")
nwb_target_sources_standalone_runtime(nwb_logserver)
if(WIN32)
    set_target_properties(nwb_logserver PROPERTIES WIN32_EXECUTABLE ON)
endif()
target_link_libraries(nwb_logserver PRIVATE nwb_logserver_core)
nwb_copy_aftermath_runtime(nwb_logserver)
