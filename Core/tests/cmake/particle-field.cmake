# Native test registration for the "particle-field" feature (Tools/test-features.json).
# Included by Runtime/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Runtime/tests/cmake/README.txt.
add_executable(liberafx_world_field_gather_tests tests/WorldFieldGatherTests.cpp)
target_link_libraries(liberafx_world_field_gather_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_world_field_gather_tests COMMAND liberafx_world_field_gather_tests)
