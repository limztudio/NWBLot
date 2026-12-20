nwb_declare_adhd_binding(nwb_adhd_harfbuzz NAMESPACE "NWB::Bindings::HarfBuzz" SOURCES "${CMAKE_CURRENT_LIST_DIR}/harfbuzz.adhd")
target_link_libraries(nwb_adhd_harfbuzz PUBLIC nwb::harfbuzz)
