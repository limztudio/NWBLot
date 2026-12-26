nwb_declare_executable(nwb_audio_tool)
nwb_mark_tool_executable(nwb_audio_tool)
nwb_target_adhd_sources(nwb_audio_tool NAMESPACE "NWB::AudioTool" SOURCES "${CMAKE_CURRENT_LIST_DIR}/*.adhd")
nwb_target_link_libraries_whole_archive(nwb_audio_tool nwb_assets_audio nwb_assets_scene)
target_link_libraries(nwb_audio_tool PRIVATE nwb_utilities_global nwb_assets_audio_import nwb_ecs_audio nwb_fs_volume nwb_tool_cli)

nwb_target_console_entry(nwb_audio_tool "utilities/audio_tool/main.adhd.h" "NWB::AudioTool::RunConsole" "audio_tool" "1")
