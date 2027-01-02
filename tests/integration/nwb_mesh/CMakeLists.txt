nwb_tool_executable_path(nwb_mesh _nwb_mesh_exe)

add_test(NAME nwb_mesh_regenerate_normals COMMAND ${CMAKE_COMMAND} -DNWB_MESH_EXE=${_nwb_mesh_exe} -DINPUT_FBX=${CMAKE_CURRENT_LIST_DIR}/assets/wedge_hard_edge.fbx
        -DOUTPUT_DIR=${PROJECT_BINARY_DIR}/tests/integration/nwb_mesh/regenerate_normals/$<CONFIG> -P ${CMAKE_CURRENT_LIST_DIR}/verify_regenerate_normals.cmake)

add_test(NAME nwb_mesh_tangent_generation COMMAND ${CMAKE_COMMAND} -DNWB_MESH_EXE=${_nwb_mesh_exe} -DINPUT_FBX=${CMAKE_CURRENT_LIST_DIR}/assets/wedge_hard_edge.fbx
        -DOUTPUT_DIR=${PROJECT_BINARY_DIR}/tests/integration/nwb_mesh/tangent_generation/$<CONFIG> -P ${CMAKE_CURRENT_LIST_DIR}/verify_tangent_generation.cmake)

add_test(NAME nwb_mesh_model_package COMMAND ${CMAKE_COMMAND} -DNWB_MESH_EXE=${_nwb_mesh_exe} -DINPUT_FBX=${CMAKE_CURRENT_LIST_DIR}/assets/wedge_hard_edge.fbx
        -DOUTPUT_DIR=${PROJECT_BINARY_DIR}/tests/integration/nwb_mesh/model_package/$<CONFIG> -P ${CMAKE_CURRENT_LIST_DIR}/verify_model_package.cmake)

set(_nwb_mesh_integration_timeout_seconds 120)

add_test(NAME nwb_mesh_refresh_trivia COMMAND ${CMAKE_COMMAND} -DNWB_MESH_EXE=${_nwb_mesh_exe}
        -DOUTPUT_DIR=${PROJECT_BINARY_DIR}/tests/integration/nwb_mesh/refresh_trivia/$<CONFIG> -P ${CMAKE_CURRENT_LIST_DIR}/verify_refresh_trivia.cmake)
set_tests_properties(nwb_mesh_refresh_trivia PROPERTIES TIMEOUT ${_nwb_mesh_integration_timeout_seconds})

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_test(NAME nwb_mesh_delayed_write_failure COMMAND ${CMAKE_COMMAND} -DNWB_MESH_EXE=${_nwb_mesh_exe} -DINPUT_FBX=${CMAKE_CURRENT_LIST_DIR}/assets/wedge_hard_edge.fbx
            -DOUTPUT_DIR=${PROJECT_BINARY_DIR}/tests/integration/nwb_mesh/delayed_write_failure/$<CONFIG> -P ${CMAKE_CURRENT_LIST_DIR}/verify_delayed_write_failure.cmake)
    set_tests_properties(nwb_mesh_delayed_write_failure PROPERTIES TIMEOUT ${_nwb_mesh_integration_timeout_seconds})
endif()
if(TARGET nwb_asset_builder AND Python3_Interpreter_FOUND)
    nwb_tool_executable_path(nwb_asset_builder _nwb_mesh_asset_builder)
    add_test(NAME nwb_mesh_collider_pipeline COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/collider_cli_tests.py"
        --nwb-mesh "${_nwb_mesh_exe}" --asset-builder "${_nwb_mesh_asset_builder}")
    set_tests_properties(nwb_mesh_collider_pipeline PROPERTIES TIMEOUT ${_nwb_mesh_integration_timeout_seconds})
    if(TARGET nwb_dependency_computer)
        nwb_tool_executable_path(nwb_dependency_computer _nwb_mesh_dep_computer)
        add_test(NAME nwb_mesh_animation_pipeline COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/animation_cli_tests.py"
            --nwb-mesh "${_nwb_mesh_exe}" --asset-builder "${_nwb_mesh_asset_builder}" --dependency-computer "${_nwb_mesh_dep_computer}" --repo-root "${PROJECT_SOURCE_DIR}")
        set_tests_properties(nwb_mesh_animation_pipeline PROPERTIES TIMEOUT ${_nwb_mesh_integration_timeout_seconds})
        unset(_nwb_mesh_dep_computer)
    endif()
    unset(_nwb_mesh_asset_builder)
endif()
unset(_nwb_mesh_exe)
unset(_nwb_mesh_integration_timeout_seconds)

nwb_declare_gtest_executable(nwb_mesh_skin_tests)
nwb_target_adhd_sources(nwb_mesh_skin_tests NAMESPACE "NWB::Tests::FbxSkinCases" SOURCES "${CMAKE_CURRENT_LIST_DIR}/skin_tests.adhd")
target_link_libraries(nwb_mesh_skin_tests PRIVATE nwb_mesh_lib)

target_include_directories(nwb_mesh_skin_tests BEFORE PRIVATE "$<TARGET_PROPERTY:nwb_mesh_lib,INTERFACE_INCLUDE_DIRECTORIES>")

nwb_declare_gtest_executable(nwb_mesh_source_tests)
nwb_target_adhd_sources(nwb_mesh_source_tests NAMESPACE "NWB::Tests::MeshSourceCases" SOURCES "${CMAKE_CURRENT_LIST_DIR}/source_tests.adhd")
target_link_libraries(nwb_mesh_source_tests PRIVATE nwb_mesh_sources)
