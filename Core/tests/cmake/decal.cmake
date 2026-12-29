# Native test registration for the "decal" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_interop_draw_description_tests tests/Interop/InteropDrawDescriptionTests.cpp)
    target_link_libraries(liberafx_interop_draw_description_tests PRIVATE liberafx_block_writer liberafx_native)
    target_compile_features(liberafx_interop_draw_description_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_interop_draw_description_tests COMMAND liberafx_interop_draw_description_tests)
    # #574 the box of a decal, in C++ and through C.
    add_executable(liberafx_interop_decal_tests tests/Interop/InteropDecalTests.cpp)
    target_link_libraries(liberafx_interop_decal_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_interop_decal_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_interop_decal_tests COMMAND liberafx_interop_decal_tests)
endif()
add_executable(liberafx_draw_description_tests tests/Renderer/DrawDescriptionTests.cpp)
target_link_libraries(liberafx_draw_description_tests PRIVATE liberafx_block_writer liberafx_runtime)
add_test(NAME liberafx_draw_description_tests COMMAND liberafx_draw_description_tests)
