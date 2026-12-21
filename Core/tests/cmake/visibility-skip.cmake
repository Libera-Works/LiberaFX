# Native test registration for the "visibility-skip" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_draw_visibility_tests tests/Renderer/DrawVisibilityTests.cpp)
target_link_libraries(liberafx_draw_visibility_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_draw_visibility_tests COMMAND liberafx_draw_visibility_tests)
