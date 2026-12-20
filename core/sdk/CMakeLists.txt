if(NWB_BUILD_PIPELINE OR NWB_BUILD_UTILITIES)
    nwb_declare_static_library(nwb_sdk_ufbx)
    nwb_target_adhd_sources(nwb_sdk_ufbx NAMESPACE "NWB::Core::Ufbx" NO_SHADERS SOURCES "${CMAKE_CURRENT_LIST_DIR}/ufbx.adhd")
    target_link_libraries(nwb_sdk_ufbx PUBLIC nwb::ufbx)

    nwb_declare_static_library(nwb_sdk_basis_image)
    nwb_target_adhd_sources(nwb_sdk_basis_image NAMESPACE "NWB::Core" NO_SHADERS SOURCES "${CMAKE_CURRENT_LIST_DIR}/basis_image.adhd")
    target_link_libraries(nwb_sdk_basis_image PUBLIC nwb::basis_universal nwb_alloc)
endif()

nwb_declare_static_library(nwb_sdk_freetype)
nwb_target_adhd_sources(nwb_sdk_freetype NAMESPACE "NWB::Core" NO_SHADERS SOURCES "${CMAKE_CURRENT_LIST_DIR}/freetype.adhd")
target_link_libraries(nwb_sdk_freetype PUBLIC nwb_alloc nwb::freetype)

nwb_declare_static_library(nwb_sdk_harfbuzz)
nwb_target_adhd_sources(nwb_sdk_harfbuzz NAMESPACE "NWB::Core" NO_SHADERS SOURCES "${CMAKE_CURRENT_LIST_DIR}/harfbuzz.adhd")
target_link_libraries(nwb_sdk_harfbuzz PUBLIC nwb::harfbuzz)

nwb_declare_static_library(nwb_sdk_rgd)
target_sources(nwb_sdk_rgd PRIVATE "${CMAKE_CURRENT_LIST_DIR}/rgd.cpp")
target_include_directories(nwb_sdk_rgd SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/3rd_parties")
target_link_libraries(nwb_sdk_rgd PUBLIC nwb_alloc PRIVATE nwb::rgd_backend)

if(WIN32)
    nwb_declare_static_library(nwb_sdk_windows_list)
    target_sources(nwb_sdk_windows_list PRIVATE "${CMAKE_CURRENT_LIST_DIR}/windows_list.cpp")
    target_link_libraries(nwb_sdk_windows_list PUBLIC nwb_alloc PRIVATE user32 gdi32)

    nwb_declare_static_library(nwb_sdk_windows_symbols)
    target_sources(nwb_sdk_windows_symbols PRIVATE "${CMAKE_CURRENT_LIST_DIR}/windows_symbols.cpp")
    target_link_libraries(nwb_sdk_windows_symbols PUBLIC nwb_alloc PRIVATE dbghelp)
endif()

