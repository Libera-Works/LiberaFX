# Native test registration for the "scalability" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_draw_levels_tests tests/Renderer/DrawLevelsTests.cpp)
    target_link_libraries(liberafx_draw_levels_tests PRIVATE liberafx_block_writer liberafx_runtime liberafx_native)
    target_compile_features(liberafx_draw_levels_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_draw_levels_tests COMMAND liberafx_draw_levels_tests)
endif()
add_executable(liberafx_lod_views_tests tests/Renderer/LodViewsTests.cpp)
target_link_libraries(liberafx_lod_views_tests PRIVATE liberafx_runtime)
target_compile_features(liberafx_lod_views_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
add_test(NAME liberafx_lod_views_tests COMMAND liberafx_lod_views_tests)
