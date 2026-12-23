# Native test registration for the "bone-points" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
# #165. Run it by hand with the fixture directory and --timings for the cost of 100 characters.
add_executable(liberafx_bone_points_tests tests/PointSets/BonePointsTests.cpp)
target_link_libraries(liberafx_bone_points_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_bone_points_tests COMMAND liberafx_bone_points_tests)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_bone_slot_fixture_tests
        COMMAND liberafx_bone_points_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/batch")
endif()
liberafx_fixture_tests(liberafx_bone_slot_fixture_tests)
