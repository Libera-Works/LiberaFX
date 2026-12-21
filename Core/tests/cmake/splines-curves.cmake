# Native test registration for the "splines-curves" feature (Tools/test-features.json).
# Included by Runtime/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Runtime/tests/cmake/README.txt.
add_executable(liberafx_point_set_curve_tests tests/PointSetCurveTests.cpp)
target_link_libraries(liberafx_point_set_curve_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_point_set_curve_tests COMMAND liberafx_point_set_curve_tests)
