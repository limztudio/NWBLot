set(_nwb_build_config_unit_timeout_seconds 30)
set(_nwb_string_literal_compiler_tests_timeout_seconds 120)

add_test(NAME nwb_build_configuration_contract_unit COMMAND "${CMAKE_COMMAND}" "-DNWB_TEST_SOURCE_DIR=${PROJECT_SOURCE_DIR}" -P "${CMAKE_CURRENT_LIST_DIR}/build_configuration_tests.cmake")
set_tests_properties(nwb_build_configuration_contract_unit PROPERTIES TIMEOUT ${_nwb_build_config_unit_timeout_seconds})

if(NWB_OBFUSCATE_STRING_LITERALS)
    set(_nwb_literal_test_target_arguments)
    if(CMAKE_CXX_COMPILER_TARGET)
        list(APPEND _nwb_literal_test_target_arguments --target "${CMAKE_CXX_COMPILER_TARGET}")
    endif()
    nwb_get_string_literal_pass_plugin_path(_nwb_literal_pass_plugin)
    add_test(NAME nwb_string_literal_compiler_tests COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/string_literal_compiler_tests.py" --compiler "${CMAKE_CXX_COMPILER}" --c-compiler "${CMAKE_C_COMPILER}"
            --runtime-object $<TARGET_OBJECTS:nwb_string_literal_runtime> --pass-plugin "${_nwb_literal_pass_plugin}" --configuration "$<CONFIG>" --source-dir "${PROJECT_SOURCE_DIR}"
            ${_nwb_literal_test_target_arguments})
    set_tests_properties(nwb_string_literal_compiler_tests PROPERTIES TIMEOUT ${_nwb_string_literal_compiler_tests_timeout_seconds})
    unset(_nwb_literal_pass_plugin)
endif()

unset(_nwb_build_config_unit_timeout_seconds)
unset(_nwb_string_literal_compiler_tests_timeout_seconds)
