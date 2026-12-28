nwb_declare_gtest_executable(nwb_audio_tests)
nwb_target_adhd_sources(nwb_audio_tests NAMESPACE "NWB::Tests::AudioCases" SOURCES "${CMAKE_CURRENT_LIST_DIR}/*.adhd")
target_link_libraries(nwb_audio_tests PRIVATE nwb_test_common_audio nwb_audio_effects nwb_audio_acoustics nwb_audio_spatial nwb_audio_events nwb_audio_music)
set_tests_properties(nwb_audio_tests PROPERTIES TIMEOUT 30)
