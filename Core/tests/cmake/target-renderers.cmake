# Native test registration for the "target-renderers" feature (Tools/test-features.json, #391).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_renderer_level_tests tests/Host/RendererLevelTests.cpp)
target_link_libraries(liberafx_renderer_level_tests PRIVATE liberafx_block_writer liberafx_runtime)
add_test(NAME liberafx_renderer_level_tests COMMAND liberafx_renderer_level_tests)
