# Native test registration for the "debug-draw" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_debug_draw_queue_tests tests/Host/DebugDrawQueueTests.cpp)
target_link_libraries(liberafx_debug_draw_queue_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_debug_draw_queue_tests COMMAND liberafx_debug_draw_queue_tests)
