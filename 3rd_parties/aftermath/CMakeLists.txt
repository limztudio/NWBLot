# NVIDIA Nsight Aftermath GPU crash dump SDK (prebuilt, vendored).
#
# The engine loads the SDK runtime dynamically, so Aftermath remains optional.
# Consumers link nwb::aftermath_headers and use nwb_copy_aftermath_runtime().
#
# License: the .dll / .so are the redistributable portions per the bundled LICENSE; the headers and
# import lib are build-time only. See LICENSE and nsight-aftermath-usage-guidelines.txt.

if(WIN32 AND NWB_OUTPUT_ARCH STREQUAL "x64")
    set(_nwb_aftermath_runtime "${CMAKE_CURRENT_LIST_DIR}/lib/windows/x64/GFSDK_Aftermath_Lib.x64.dll")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NWB_OUTPUT_ARCH STREQUAL "x64")
    set(_nwb_aftermath_runtime "${CMAKE_CURRENT_LIST_DIR}/lib/linux/x64/libGFSDK_Aftermath_Lib.x64.so")
else()
    set(_nwb_aftermath_runtime "")
endif()

nwb_declare_vendor_headers(nwb_vendor_aftermath_headers nwb::aftermath_headers "${CMAKE_CURRENT_LIST_DIR}/include")
if(_nwb_aftermath_runtime AND EXISTS "${_nwb_aftermath_runtime}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_nwb_aftermath_runtime}")
    file(STRINGS "${_nwb_aftermath_runtime}" _nwb_aftermath_first_line LIMIT_INPUT 64 LIMIT_COUNT 1)
    if(_nwb_aftermath_first_line STREQUAL "version https://git-lfs.github.com/spec/v1")
        message(STATUS "Skipping NVIDIA Aftermath because its runtime is a Git LFS pointer. Run git lfs pull --include=3rd_parties/aftermath/** to enable it.")
    else()
        target_compile_definitions(nwb_vendor_aftermath_headers INTERFACE NWB_WITH_AFTERMATH=1)
        set_property(GLOBAL PROPERTY NWB_AFTERMATH_RUNTIME "${_nwb_aftermath_runtime}")
    endif()
endif()

# Copy the Aftermath runtime next to ${target}'s executable so the dynamic load resolves it from the
# application directory. No-op when the runtime is unavailable for the current platform.
function(nwb_copy_aftermath_runtime target)
    get_property(_runtime GLOBAL PROPERTY NWB_AFTERMATH_RUNTIME)
    if(NOT _runtime)
        return()
    endif()
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${_runtime}")
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${_runtime}" "$<TARGET_FILE_DIR:${target}>"
        COMMENT "Copying NVIDIA Aftermath runtime next to ${target}"
        VERBATIM
    )
    if(NOT WIN32)
        set_property(TARGET ${target} APPEND PROPERTY BUILD_RPATH "$ORIGIN")
    endif()
endfunction()
