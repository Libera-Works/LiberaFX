# Native test registration for the "point-set-ribbons" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_point_set_sort_tests tests/PointSets/PointSetSortTests.cpp)
target_link_libraries(liberafx_point_set_sort_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_point_set_sort_tests COMMAND liberafx_point_set_sort_tests)
