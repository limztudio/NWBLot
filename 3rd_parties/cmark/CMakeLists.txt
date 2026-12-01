if(TARGET nwb::cmark)
    return()
endif()

find_package(Threads REQUIRED)

add_library(nwb_vendor_cmark STATIC
    "${CMAKE_CURRENT_LIST_DIR}/src/arena.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/blocks.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/buffer.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/cmark.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/cmark_ctype.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/commonmark.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/footnotes.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/houdini_href_e.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/houdini_html_e.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/houdini_html_u.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/html.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/inlines.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/iterator.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/latex.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/linked_list.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/man.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/map.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/node.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/plaintext.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/plugin.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/references.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/registry.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/render.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/scanners.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/syntax_extension.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/utf8.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/xml.c"
    "${CMAKE_CURRENT_LIST_DIR}/extensions/autolink.c"
    "${CMAKE_CURRENT_LIST_DIR}/extensions/core-extensions.c"
    "${CMAKE_CURRENT_LIST_DIR}/extensions/ext_scanners.c"
    "${CMAKE_CURRENT_LIST_DIR}/extensions/strikethrough.c"
    "${CMAKE_CURRENT_LIST_DIR}/extensions/table.c"
    "${CMAKE_CURRENT_LIST_DIR}/extensions/tagfilter.c"
    "${CMAKE_CURRENT_LIST_DIR}/extensions/tasklist.c"
)
add_library(nwb::cmark ALIAS nwb_vendor_cmark)

target_compile_definitions(nwb_vendor_cmark
    PUBLIC
        CMARK_GFM_STATIC_DEFINE
        CMARK_USE_CMAKE_HEADERS
)
if(WIN32)
    target_compile_definitions(nwb_vendor_cmark PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

target_include_directories(nwb_vendor_cmark SYSTEM
    PUBLIC
        "${CMAKE_CURRENT_LIST_DIR}/src/include"
        "${CMAKE_CURRENT_LIST_DIR}/extensions/include"
    PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/src"
        "${CMAKE_CURRENT_LIST_DIR}/extensions"
)

target_link_libraries(nwb_vendor_cmark PRIVATE Threads::Threads)

nwb_disable_vendor_warnings(nwb_vendor_cmark)
nwb_apply_debug_symbols(nwb_vendor_cmark)
nwb_skip_unity_build_sources(
    "${CMAKE_CURRENT_LIST_DIR}/src/latex.c"
    "${CMAKE_CURRENT_LIST_DIR}/src/man.c"
    "${CMAKE_CURRENT_LIST_DIR}/extensions/strikethrough.c"
    "${CMAKE_CURRENT_LIST_DIR}/extensions/table.c"
)
