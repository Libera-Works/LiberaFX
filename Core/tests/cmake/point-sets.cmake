# Native test registration for the "point-sets" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_point_set_tests tests/PointSets/PointSetTests.cpp)
target_link_libraries(liberafx_point_set_tests PRIVATE liberafx_runtime liberafx_native) # the library for libera_point_set_table_read
add_test(NAME liberafx_point_set_tests COMMAND liberafx_point_set_tests)
add_executable(liberafx_point_set_basis_tests tests/PointSets/PointSetBasisTests.cpp)
target_link_libraries(liberafx_point_set_basis_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_point_set_basis_tests COMMAND liberafx_point_set_basis_tests)
add_executable(liberafx_gpu_point_set_tests tests/Gpu/GpuPointSetSourceTests.cpp)
target_link_libraries(liberafx_gpu_point_set_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_gpu_point_set_tests COMMAND liberafx_gpu_point_set_tests)
# The Point Sets of an effect from a pool (#193).
add_executable(liberafx_spare_point_sets_tests tests/PointSets/SparePointSetsTests.cpp)
target_link_libraries(liberafx_spare_point_sets_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_spare_point_sets_tests COMMAND liberafx_spare_point_sets_tests)
add_executable(liberafx_point_set_reuse_tests tests/PointSets/PointSetReuseTests.cpp)
target_link_libraries(liberafx_point_set_reuse_tests PRIVATE liberafx_native)
target_compile_features(liberafx_point_set_reuse_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_point_set_reuse_tests COMMAND liberafx_point_set_reuse_tests
        "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples" "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/point-set")
else()
    add_test(NAME liberafx_point_set_reuse_tests COMMAND liberafx_point_set_reuse_tests)
endif()
set_tests_properties(liberafx_point_set_reuse_tests PROPERTIES SKIP_RETURN_CODE 77)
liberafx_fixture_tests(liberafx_point_set_reuse_tests)
