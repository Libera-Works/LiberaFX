# Native test registration for the "render-views" feature (Tools/test-features.json).
# Included by Runtime/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Runtime/tests/cmake/README.txt.
add_executable(liberafx_render_views_tests tests/RenderViewsTests.cpp)
target_link_libraries(liberafx_render_views_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_render_views_tests COMMAND liberafx_render_views_tests)
