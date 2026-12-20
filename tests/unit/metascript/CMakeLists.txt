nwb_declare_gtest_executable(nwb_metascript_tests)
nwb_target_adhd_sources(nwb_metascript_tests NAMESPACE "NWB::Tests::Metascript" SOURCES "${CMAKE_CURRENT_LIST_DIR}/*.adhd")
target_link_libraries(nwb_metascript_tests PRIVATE nwb_metascript_adhd nwb_common nwb_alloc nwb_graphics)

if(TARGET nwb_adhd_compiler)
    nwb_target_adhd_sources(nwb_metascript_tests NAMESPACE "NWB::Tests" SOURCES "${CMAKE_CURRENT_LIST_DIR}/generated/*.adhd")
endif()
