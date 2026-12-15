# Native test registration for the "point-sets" feature (Tools/test-features.json).
# Included by Runtime/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Runtime/tests/cmake/README.txt.
add_executable(liberafx_point_set_tests tests/PointSetTests.cpp)
target_link_libraries(liberafx_point_set_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_point_set_tests COMMAND liberafx_point_set_tests)
add_executable(liberafx_point_set_basis_tests tests/PointSetBasisTests.cpp)
target_link_libraries(liberafx_point_set_basis_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_point_set_basis_tests COMMAND liberafx_point_set_basis_tests)
add_executable(liberafx_gpu_point_set_tests tests/GpuPointSetSourceTests.cpp)
target_link_libraries(liberafx_gpu_point_set_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_gpu_point_set_tests COMMAND liberafx_gpu_point_set_tests)
