nwb_declare_static_library(nwb_ecs_audio_components)
nwb_target_adhd_sources(nwb_ecs_audio_components NAMESPACE "NWB::Impl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/components.adhd")
target_link_libraries(nwb_ecs_audio_components PUBLIC nwb_ecs nwb_assets nwb_audio_spatial nwb_audio_events nwb_audio_music)

nwb_declare_static_library(nwb_ecs_audio)
nwb_target_adhd_sources(nwb_ecs_audio NAMESPACE "NWB::Impl" SOURCES "${CMAKE_CURRENT_LIST_DIR}/system.adhd")
target_link_libraries(nwb_ecs_audio PUBLIC nwb_ecs_audio_components nwb_audio_streams nwb_audio_music_player nwb_audio_acoustics nwb_ecs_scene)
