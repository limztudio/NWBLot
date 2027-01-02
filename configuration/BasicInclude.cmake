include_guard(GLOBAL)

if(NOT DEFINED NWB_ENGINE_ROOT)
    get_filename_component(NWB_ENGINE_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()

function(nwb_apply_basic_include target)
    target_include_directories(${target} PRIVATE "$<BUILD_INTERFACE:${NWB_ENGINE_ROOT}>")
    if(NOT CMAKE_SOURCE_DIR STREQUAL NWB_ENGINE_ROOT)
        target_include_directories(${target} PRIVATE "$<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}>")
    endif()
endfunction()
