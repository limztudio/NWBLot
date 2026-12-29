if(TARGET nwb_tex_conv)
    set(_nwb_texture_smoke_runtime_root "${CMAKE_BINARY_DIR}/Testing/texture_smoke_runtime/$<CONFIG>")
    set(_nwb_texture_smoke_generated_asset_root "${_nwb_texture_smoke_runtime_root}/generated_project/assets")
    set(_nwb_texture_smoke_generated_texture_directory "${_nwb_texture_smoke_generated_asset_root}/textures")
    set(_nwb_texture_smoke_source_png "${_nwb_texture_smoke_generated_texture_directory}/smoke_pattern_source.png")
    set(_nwb_texture_smoke_source_nwb "${_nwb_texture_smoke_generated_texture_directory}/smoke_pattern.nwb")
    set(_nwb_texture_smoke_source_tex "${_nwb_texture_smoke_generated_texture_directory}/smoke_pattern.tex")
    set(_nwb_texture_smoke_generator "${CMAKE_CURRENT_LIST_DIR}/generate_texture_smoke_input.py")

    nwb_declare_executable(nwb_texture_smoke)
    nwb_target_adhd_sources(nwb_texture_smoke NAMESPACE "NWB::Tests::Smoke" SOURCES
            "${CMAKE_CURRENT_LIST_DIR}/texture/texture_smoke_project.adhd"
            "${CMAKE_CURRENT_LIST_DIR}/subsystems/texture_smoke_subsystem.adhd"
        )
    nwb_configure_runtime_smoke_target(nwb_texture_smoke "${_nwb_texture_smoke_runtime_root}" "project/project"
        SUBSYSTEM_LIBS nwb_subsystem_renderer nwb_subsystem_mesh)

    add_custom_command(OUTPUT "${_nwb_texture_smoke_source_nwb}" "${_nwb_texture_smoke_source_tex}" COMMAND "${CMAKE_COMMAND}" -E make_directory "${_nwb_texture_smoke_generated_texture_directory}"
        COMMAND "${Python3_EXECUTABLE}" "${_nwb_texture_smoke_generator}" --output "${_nwb_texture_smoke_source_png}" COMMAND "$<COMMAND_CONFIG:$<TARGET_FILE:nwb_tex_conv>>" "${_nwb_texture_smoke_source_png}" --output "${_nwb_texture_smoke_source_nwb}" --force DEPENDS
            nwb_tex_conv "${_nwb_texture_smoke_generator}" "${PROJECT_SOURCE_DIR}/tests/common/png_fixture.py" COMMENT "Generating NWB texture smoke source asset for $<CONFIG>..." VERBATIM USES_TERMINAL)

    nwb_add_fixture_smoke_assets(nwb_texture_smoke_assets texture_smoke "${_nwb_texture_smoke_runtime_root}" "texture"
        EXTRA_ASSET_ROOTS "${_nwb_texture_smoke_generated_asset_root}"
        EXTRA_DEPENDS "${_nwb_texture_smoke_source_nwb}" "${_nwb_texture_smoke_source_tex}")
    add_dependencies(nwb_texture_smoke nwb_texture_smoke_assets)

    nwb_add_window_capture_smoke(nwb_texture_capture_smoke texture_smoke_capture.bmp "$<TARGET_FILE:nwb_texture_smoke>" "${_nwb_texture_smoke_runtime_root}" "NWB Texture Smoke" "--application-capture"
        "--application-capture-frame-count" "${_nwb_texture_smoke_capture_frame_count}"
        "--expect-texture-smoke" "--expect-log-message" "TextureSmokeProject: bounded sRGB clear edges preserve alpha and neighboring pixels" "--reject-log-message" "[ERROR]" "--reject-log-message" "failed to resolve shader")

    unset(_nwb_texture_smoke_runtime_root)
    unset(_nwb_texture_smoke_generated_asset_root)
    unset(_nwb_texture_smoke_generated_texture_directory)
    unset(_nwb_texture_smoke_source_png)
    unset(_nwb_texture_smoke_source_nwb)
    unset(_nwb_texture_smoke_source_tex)
    unset(_nwb_texture_smoke_generator)
else()
    message(STATUS "Skipping texture smoke; nwb_tex_conv is unavailable.")
endif()
