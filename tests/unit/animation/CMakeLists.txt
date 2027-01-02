nwb_declare_gtest_executable(nwb_animation_tests)
nwb_target_adhd_sources(nwb_animation_tests NAMESPACE "NWB::Tests::AnimationCases" SOURCES "${CMAKE_CURRENT_LIST_DIR}/suite.adhd")
nwb_target_link_libraries_whole_archive(nwb_animation_tests nwb_assets_animation nwb_assets_skeleton nwb_assets_animation_components)
target_link_libraries(nwb_animation_tests PRIVATE
    nwb_ecs_animation
    nwb_ecs_animation_components
    nwb_ecs_model
    nwb_assets_model
    nwb_ecs_scene
    nwb_ecs_mesh_components
    nwb_ecs_skeleton
    nwb_common
    nwb_alloc
)
if(NWB_BUILD_PIPELINE)
    nwb_declare_gtest_executable(nwb_animation_cook_tests)
    nwb_target_adhd_sources(nwb_animation_cook_tests NAMESPACE "NWB::Tests::AnimationCookCases" SOURCES "${CMAKE_CURRENT_LIST_DIR}/cook_cases.adhd")
    target_compile_definitions(nwb_animation_cook_tests PRIVATE NWB_COOK=1)
    target_link_libraries(nwb_animation_cook_tests PRIVATE nwb_assets_animation_cook nwb_common nwb_alloc)
endif()
