include("${CMAKE_CURRENT_LIST_DIR}/../configuration/UnityBuild.cmake")

function(nwb_declare_vendor_headers target alias include_directory)
    if(TARGET ${alias})
        return()
    endif()
    add_library(${target} INTERFACE)
    add_library(${alias} ALIAS ${target})
    target_include_directories(${target} SYSTEM INTERFACE "${include_directory}")
    get_filename_component(_inc_abs "${include_directory}" ABSOLUTE)
    file(TO_CMAKE_PATH "${_inc_abs}" _inc_cmake)
    set_property(GLOBAL APPEND PROPERTY _NWB_CLANG_IMPORTER_SYSTEM_INCLUDES "${_inc_cmake}")
endfunction()

function(nwb_disable_vendor_warnings target)
    if(NWB_COMPILER_FRONTEND_MSVC)
        target_compile_options(${target} PRIVATE /W0)
    else()
        target_compile_options(${target} PRIVATE -w)
    endif()
endfunction()

# Match the engine CRT and iterator-debug level to avoid lld-link mismatches.
# Keep vendor warning and RTTI settings; the engine uses dbg/opt/fin/tooldbg configurations.
function(nwb_match_engine_runtime target)
    if(NOT TARGET ${target})
        return()
    endif()
    nwb_apply_engine_runtime(${target})
endfunction()

function(nwb_optimize_vendor_toolchain target)
    if(NOT TARGET ${target})
        return()
    endif()
    set_target_properties(${target} PROPERTIES NWB_OPTIMIZE_VENDOR_TOOLCHAIN TRUE)
    target_compile_definitions(${target} PRIVATE $<$<CONFIG:dbg>:NDEBUG>)
    if(NWB_COMPILER_FRONTEND_MSVC)
        target_compile_options(${target} PRIVATE
            $<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<CONFIG:tooldbg>>:/Od>
            $<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<CONFIG:dbg,opt,fin>>:/O2>
        )
    else()
        target_compile_options(${target} PRIVATE
            $<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<CONFIG:tooldbg>>:-O0>
            $<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<CONFIG:dbg,opt,fin>>:-O2>
        )
    endif()
endfunction()

add_subdirectory(CLI11)
add_subdirectory(cxxopts)
add_subdirectory(tsl)
add_subdirectory(miniz)
add_subdirectory(miniaudio)
add_subdirectory(dr_libs)
add_subdirectory(ogg)
add_subdirectory(vorbis)
add_subdirectory(opus)
add_subdirectory(opusfile)
add_subdirectory(qoi)
add_subdirectory(tinyexr)
add_subdirectory(tinydds)
add_subdirectory(tinyxml2)
add_subdirectory(nlohmann_json)
add_subdirectory(rapidjson)
add_subdirectory(zlib)
add_subdirectory(harfbuzz)
add_subdirectory(freetype)
add_subdirectory(vulkan_headers)
add_subdirectory(volk)
add_subdirectory(aftermath)
add_subdirectory(VulkanMemoryAllocator)
if(NWB_BUILD_UTILITIES)
    add_subdirectory(ufbx)
endif()
add_subdirectory(curl)
add_subdirectory(libmicrohttpd)
add_subdirectory(oneTBB)
add_subdirectory(siphash)
add_subdirectory(llvm_libc)
add_subdirectory(blake3)
add_subdirectory(xxhash)
add_subdirectory(llvm)
add_subdirectory(libclang)
add_subdirectory(unordered_dense)
add_subdirectory(lz4)
add_subdirectory(cmark)
add_subdirectory(spirv_headers)
add_subdirectory(spirv_tools)
add_subdirectory(glslang)
add_subdirectory(slang)
add_subdirectory(googletest)                       # unit-test framework (gtest) for the engine test suites
nwb_match_engine_runtime(gtest)
add_subdirectory(wmi)

# Policy section 1.1: static C/C++ vendor libraries linked by engine targets must use the engine CRT and
# _ITERATOR_DEBUG_LEVEL. The helper is guarded so platform-specific targets (for example vendored curl) are safe.
foreach(_nwb_engine_static_vendor_target
    nwb_vendor_volk
    nwb_vendor_ufbx
    nwb_vendor_curl
    nwb_vendor_microhttpd
    nwb_vendor_miniz
    nwb_vendor_miniaudio
    nwb_vendor_dr_flac
    nwb_vendor_ogg
    nwb_vendor_vorbis
    nwb_vendor_opus
    nwb_vendor_opusfile
    nwb_vendor_zlib
    nwb_vendor_freetype
    nwb_vendor_harfbuzz
    nwb_vendor_wmi
    nwb_vendor_xxhash
    nwb_vendor_blake3
    nwb_vendor_llvm
    nwb_vendor_libclang
    nwb_vendor_lz4
    nwb_vendor_cmark
    nwb_vendor_spirv_tools
    nwb_vendor_glslang
    nwb_vendor_slang
    nwb_vendor_slangc
)
    nwb_match_engine_runtime(${_nwb_engine_static_vendor_target})
endforeach()

foreach(_nwb_vendor_toolchain_target
    nwb_vendor_blake3
    nwb_vendor_xxhash
    nwb_vendor_llvm
    nwb_vendor_libclang
    nwb_vendor_spirv_tools
    nwb_vendor_glslang
    nwb_vendor_slang
    nwb_vendor_slangc
)
    nwb_optimize_vendor_toolchain(${_nwb_vendor_toolchain_target})
endforeach()

# Radeon GPU Detective (RGD) in-process .rgd decoder + its vendored dependencies.
add_subdirectory(zstd)                             # rdf's compression backend (flattened out of rdf/imported)
add_subdirectory(jpeg_compressor)
add_subdirectory(basis_universal)                  # UASTC encoder; shares miniz/zstd and official image codecs
nwb_match_engine_runtime(nwb_vendor_jpeg_compressor)
nwb_match_engine_runtime(nwb_vendor_basis_universal)
add_subdirectory(rdf)
add_subdirectory(comgr)
# system_info gates its rdf::ChunkFile / rdfChunkFile* Parse overloads (and the amdrdf link that supplies the
# rdf C++ bindings) behind this flag — upstream's top-level sets it; our flattened wiring must too, or RGD and
# the RMT backend reference SystemInfoReader::Parse / DriverOverridesReader::Parse overloads that were compiled
# out of system_info.lib.
set(SYSTEM_INFO_BUILD_RDF_INTERFACES ON)
add_subdirectory(system_info_utils)
add_subdirectory(isa_spec_manager)
add_subdirectory(comgr_utils)
add_subdirectory(dev_driver)
add_subdirectory(pevents)
add_subdirectory(pix_events)
add_subdirectory(rmv)                              # RMT parser/backend (page-fault resource history)
add_subdirectory(radeon_gpu_detective)

# Align every RGD-stack static lib's CRT + debug iterator level with the engine's (see nwb_match_engine_runtime).
foreach(_nwb_rgd_target amdrdf zstd system_info isa_decoder ComgrUtils pix_events_decoder RmvParser RmvBackend rgd_backend)
    nwb_match_engine_runtime(${_nwb_rgd_target})
endforeach()

foreach(_nwb_inc_target
    nwb_tbb_headers
    nwb_vendor_tbb
    nwb_vendor_volk
    nwb_vendor_libclang
    nwb_vendor_freetype
    nwb_vendor_harfbuzz
    nwb_vendor_ufbx
    gtest
    nwb_vendor_microhttpd
    nwb_vendor_basis_universal
)
    if(TARGET ${_nwb_inc_target})
        get_target_property(_nwb_iface_incs ${_nwb_inc_target} INTERFACE_INCLUDE_DIRECTORIES)
        if(_nwb_iface_incs)
            foreach(_raw_inc IN LISTS _nwb_iface_incs)
                if(_raw_inc MATCHES "^\\$<BUILD_INTERFACE:(.+)>$")
                    set(_raw_inc "${CMAKE_MATCH_1}")
                endif()
                if(NOT _raw_inc MATCHES "\\$<")
                    get_filename_component(_abs_inc "${_raw_inc}" ABSOLUTE)
                    file(TO_CMAKE_PATH "${_abs_inc}" _cmake_inc)
                    set_property(GLOBAL APPEND PROPERTY _NWB_CLANG_IMPORTER_SYSTEM_INCLUDES "${_cmake_inc}")
                endif()
            endforeach()
        endif()
    endif()
endforeach()

function(_nwb_apply_vendor_default_optimization directory)
    get_property(_nwb_vendor_targets DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
    foreach(_nwb_vendor_target IN LISTS _nwb_vendor_targets)
        get_target_property(_nwb_vendor_imported "${_nwb_vendor_target}" IMPORTED)
        if(_nwb_vendor_imported)
            continue()
        endif()
        get_target_property(_nwb_vendor_alias "${_nwb_vendor_target}" ALIASED_TARGET)
        if(_nwb_vendor_alias)
            continue()
        endif()
        get_target_property(_nwb_vendor_type "${_nwb_vendor_target}" TYPE)
        if(_nwb_vendor_type STREQUAL "INTERFACE_LIBRARY" OR _nwb_vendor_type STREQUAL "UTILITY")
            continue()
        endif()
        get_target_property(_nwb_vendor_toolchain_opt "${_nwb_vendor_target}" NWB_OPTIMIZE_VENDOR_TOOLCHAIN)
        if(_nwb_vendor_toolchain_opt)
            continue()
        endif()
        nwb_apply_optimization(${_nwb_vendor_target})
    endforeach()

    get_property(_nwb_vendor_subdirs DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    foreach(_nwb_vendor_subdir IN LISTS _nwb_vendor_subdirs)
        _nwb_apply_vendor_default_optimization("${_nwb_vendor_subdir}")
    endforeach()
endfunction()

_nwb_apply_vendor_default_optimization("${CMAKE_CURRENT_SOURCE_DIR}")
