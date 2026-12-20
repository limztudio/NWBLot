nwb_declare_adhd_binding(nwb_tex_conv_basis_image NAMESPACE "NWB::TexConv" SOURCES "${CMAKE_CURRENT_LIST_DIR}/sdk/basis_image.adhd")
target_link_libraries(nwb_tex_conv_basis_image PUBLIC nwb::basis_universal nwb_alloc)

nwb_declare_executable(nwb_tex_conv)
nwb_mark_tool_executable(nwb_tex_conv)
nwb_target_adhd_sources(nwb_tex_conv NAMESPACE "NWB::TexConv" SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/*.adhd"
)
target_sources(nwb_tex_conv PRIVATE "${CMAKE_CURRENT_LIST_DIR}/basis_encoder.cpp")
target_link_libraries(nwb_tex_conv PUBLIC nwb_utilities_global PRIVATE nwb_common nwb_alloc nwb_tex_conv_basis_image nwb_tool_cli)

nwb_target_console_entry(nwb_tex_conv "utilities/tex_conv/main.adhd.h" "NWB::TexConv::RunConsole" "tex_conv" "NWB::TexConv::s_TexConvExitFatal")
