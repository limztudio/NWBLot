set(NWB_ADHD_EXCLUDE_FROM_SHADER_DISCOVERY ON)

if(TARGET nwb_impl_adhd_headers)
    set(NWB_ADHD_HEADER_BUNDLE nwb_impl_adhd_headers)
endif()

add_subdirectory(common)

function(nwb_declare_gtest_executable target)
    nwb_declare_executable(${target})
    target_sources(${target} PRIVATE "${CMAKE_SOURCE_DIR}/tests/common/gtest_entry.cpp")
    nwb_target_adhd_sources(${target} NAMESPACE "NWB::Tests::GTestMain" SOURCES "${CMAKE_SOURCE_DIR}/tests/common/gtest_nwb_main.adhd")
    target_link_libraries(${target} PRIVATE nwb_common nwb_alloc nwb_test_common)
    add_test(NAME ${target} COMMAND ${target})
endfunction()

find_package(Python3 COMPONENTS Interpreter REQUIRED)

set(NWB_TEST_SKIP_RETURN_CODE 77)
set(NWB_TEST_DISPLAY_RESOURCE_LOCK nwb_display)

add_subdirectory(unit)
add_subdirectory(integration)
add_subdirectory(smoke)
add_subdirectory(name_symbols)
add_subdirectory(performance)
