nwb_declare_static_library(nwb_mesh_ufbx)
nwb_target_adhd_sources(nwb_mesh_ufbx NAMESPACE "NWB::NwbMesh::Ufbx" NO_SHADERS SOURCES "${CMAKE_CURRENT_LIST_DIR}/sdk/ufbx.adhd")
target_link_libraries(nwb_mesh_ufbx PUBLIC nwb::ufbx)

nwb_declare_static_library(nwb_mesh_sources)
nwb_target_adhd_sources(nwb_mesh_sources NAMESPACE "NWB::NwbMesh::Source" NO_SHADERS SOURCES "${CMAKE_CURRENT_LIST_DIR}/source/*.adhd")
target_link_libraries(nwb_mesh_sources PUBLIC nwb_common nwb_xml nwb_mesh_ufbx nwb_sdk_basis_image nwb::nlohmann_json nwb::miniz)

file(GLOB _nwb_mesh_lib_adhd CONFIGURE_DEPENDS LIST_DIRECTORIES false "${CMAKE_CURRENT_LIST_DIR}/*.adhd")
list(REMOVE_ITEM _nwb_mesh_lib_adhd "${CMAKE_CURRENT_LIST_DIR}/main.adhd")

nwb_declare_static_library(nwb_mesh_lib)
nwb_target_adhd_sources(nwb_mesh_lib NAMESPACE "NWB::NwbMesh" SOURCES ${_nwb_mesh_lib_adhd})
target_link_libraries(nwb_mesh_lib PUBLIC nwb_utilities_global nwb_assets_mesh_metadata nwb_core_mesh nwb_common nwb_alloc nwb_cpu_task nwb_mesh_sources nwb_tool_cli)
target_compile_definitions(nwb_mesh_lib PUBLIC __TBB_NO_IMPLICIT_LINKAGE=1 __TBBMALLOC_NO_IMPLICIT_LINKAGE=1)
unset(_nwb_mesh_lib_adhd)

nwb_declare_executable(nwb_mesh)
set_target_properties(nwb_mesh PROPERTIES OUTPUT_NAME nwb_mesh)
nwb_mark_tool_executable(nwb_mesh)
nwb_target_adhd_sources(nwb_mesh NAMESPACE "NWB::NwbMesh" SOURCES "${CMAKE_CURRENT_LIST_DIR}/main.adhd")
target_link_libraries(nwb_mesh PUBLIC nwb_utilities_global PRIVATE nwb_mesh_lib)

target_include_directories(nwb_mesh BEFORE PRIVATE "$<TARGET_PROPERTY:nwb_mesh_lib,INTERFACE_INCLUDE_DIRECTORIES>")

nwb_target_console_entry(nwb_mesh "utilities/nwb_mesh/main.adhd.h" "NWB::NwbMesh::RunConsole" "nwb_mesh" "NWB::NwbMesh::s_NwbMeshEntryFailure")
