# Native test registration for the "view-boxes" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_view_boxes_tests tests/Renderer/ViewBoxesTests.cpp)
target_link_libraries(liberafx_view_boxes_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_view_boxes_tests COMMAND liberafx_view_boxes_tests)
