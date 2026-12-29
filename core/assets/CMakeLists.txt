nwb_declare_static_library(nwb_assets)
target_sources(nwb_assets PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/auto_registration.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/binary_payload_io.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/module.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/paths.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/registry.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/manager.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/shader_hot_reload.cpp"
)
nwb_target_native_directories(nwb_assets PRIVATE HEADERS_ONLY "${CMAKE_CURRENT_LIST_DIR}")
target_link_libraries(nwb_assets PUBLIC nwb_common)

nwb_declare_static_library(nwb_assets_input_list)
nwb_target_sources(nwb_assets_input_list PRIVATE "${CMAKE_CURRENT_LIST_DIR}/input_list.cpp")
target_link_libraries(nwb_assets_input_list PUBLIC nwb_common)

if(NWB_BUILD_PIPELINE)
    add_subdirectory(cook)
    add_subdirectory(gather)
endif()

add_subdirectory(bunch)
add_subdirectory(volume)

