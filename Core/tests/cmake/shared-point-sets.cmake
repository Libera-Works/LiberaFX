# Native test registration for the "shared-point-sets" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_shared_point_sets_tests tests/PointSets/SharedPointSetsTests.cpp)
target_link_libraries(liberafx_shared_point_sets_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_shared_point_sets_tests COMMAND liberafx_shared_point_sets_tests)
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_interop_shared_point_sets_tests tests/Interop/InteropSharedPointSetsTests.cpp)
    target_link_libraries(liberafx_interop_shared_point_sets_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_interop_shared_point_sets_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_interop_shared_point_sets_tests COMMAND liberafx_interop_shared_point_sets_tests)
endif()
